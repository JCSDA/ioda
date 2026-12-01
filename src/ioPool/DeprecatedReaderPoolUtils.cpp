/*
 * (C) Copyright 2022-2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */
/// \file DeprecatedReaderPoolUtils.cpp
/// \brief Utilities used only by the deprecated reader pools (SinglePool,
/// NonoverlappingPool, PrepInputFiles) and ioda-buildInputFileSet.x
///
/// DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option

#include "ioda/ioPool/DeprecatedReaderPoolUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numeric>
#include <set>
#include <sstream>

#include "eckit/config/YAMLConfiguration.h"
#include "eckit/geometry/Point2.h"
#include "eckit/mpi/Comm.h"
#include "gsl/gsl-lite.hpp"
#include "ioda/Attributes/AttrUtils.h"
#include "ioda/Copying.h"
#include "ioda/Engines/EngineUtils.h"
#include "ioda/Engines/WriterFactory.h"
#include "ioda/Group.h"
#include "ioda/Variables/Fill.h"
#include "ioda/Variables/VarUtils.h"
#include "ioda/Variables/Variable.h"
#include "ioda/core/IodaUtils.h"
#include "ioda/defs.h"
#include "ioda/distribution/Distribution.h"
#include "ioda/ioPool/ReaderPoolUtils.h"
#include "ioda/ioPool/ReaderPoolUtilsDetail.h"
#include "oops/mpi/mpi.h"
#include "oops/util/Logger.h"
#include "oops/util/missingValues.h"

namespace ioda {
namespace IoPool {

//--------------------------------------------------------------------------------
// Tag values need to be non-negative, so reserve the values from zero to n for
// sending/receiving auxiliary data besides variable data. Then start the variable
// numbering from n+1 to generate unique tag values for the variable data transfers.
static const int msgIsSize = 1;
static const int msgIsData = 2;

static const int msgIsVariableSize = 0;
static const int mpiVariableNumberStart = 1;

//--------------------------------------------------------------------------------
// Function declarations for "private" functions
//--------------------------------------------------------------------------------

/// @brief add supplemental attributes that come from the io pool object
/// @param ioPool io pool object holding information to be saved in attributes
/// @param targetCommAllSize targeted size of the commAll communicator group
/// @param targetCommPoolSize targeted size of the commPool communicator group
/// @param destGroup output ioda Group object that will receive the new attributes
void readerAddSupplementalAttributes(const ReaderPoolBase & ioPool,
                                     const int targetCommAllSize,
                                     const int targetCommPoolSize,
                                     ioda::Group & destGroup);

/// @brief remove the special file preparation group from the lists
/// descibing the group structure
/// @param varList is the list of variables (not dimension scales).
/// @param dimVarList is the list of dimension scales.
/// @param dimsAttachedToVars is the mapping of the scales attached to each variable.
void readerRemoveFilePrepGroup(VarUtils::Vec_Named_Variable & varList,
                               VarUtils::Vec_Named_Variable & dimVarList,
                               VarUtils::VarDimMap & dimsAttachedToVars);

/// @brief build file that holds file preparation information
/// @details There needs to be a means for the standalone application to be run on a
/// single process to prepare files for the downstream MPI configuration (which could
/// be many MPI tasks, and multiple tasks be assigned to the io pool). In the standalone
/// application case (ie, external file prep mode) there also exists information about
/// the original source file that will not be visible in the prepared file set, so the
/// prep info file also holds that information. An example is how many locations were
/// in the original source file and of these location how many got filtered out due
/// to the time window filter and QC checks (performed by the standalone app).
/// @param ioPool ReaderPoolBase object
/// @param targetCommAllSize targeted size of the commAll communicator group
/// @param targetCommPoolSize targeted size of the commPool communicator group
/// @param allNlocs number of locations for each rank the commAll communicator group
/// @param ioPoolRanks rank number in the commAll communicator group
/// @details -1 indicates that a rank is not in the io pool
/// @param assocRanks associated rank number
/// @details Each io pool member is associated with itself, and the non io pool members
/// is associated with a pool member rank. This allos the reconstruction of the rank
/// assignments which then describe how the data in the prepared input files are mapped
/// across MPI tasks in the commAll communicator group.
void readerBuildPrepInfoFile(const ReaderPoolBase & ioPool,
                             const int targetCommAllSize,
                             const int targetCommPoolSize,
                             const std::vector<int> & allNlocs,
                             const std::vector<int> & ioPoolRanks,
                             const std::vector<int> & assocRanks);

/// @brief emulate the formation of the io pool by the MPI split communicator command
/// @details This function emulates running the MPI split communcator when you have
/// the epected MPI communicator group for splitting. This function is intended to be
/// used by the standalone app that creates the input file set offline.
/// @param targetCommSize targeted number of ranks in "all" communicator group
/// @param rankGrouping map showing how the ranks are grouped together in the target io pool
/// @param assocAllRanks shows association between a given rank and the io pool it belongs to
/// @param ioPoolRanks shows which ranks belong to the io pool, as well as their pool rank
void emulateMpiSplitComm(const int targetCommSize, const IoPoolGroupMap & rankGrouping,
                         std::vector<int> & assocAllRanks, std::vector<int> & ioPoolRanks);

/// @brief Emulate the Round Robin MPI distribution
/// @details This funcion is intended to be used by the standalone application that builds
/// the input file set. The standalone app is to be run on a single process so it needs
/// a way to emulate the round robin distribution.
/// @param targetCommSize targeted number of ranks in "all" communicator group
/// @param sourceLocIndices index list generated by initSourceIndices
/// @param sourceRecNums record numbers generated by assignRecordNumbers
/// @param locIndicesAllRanks contains distributed locations for all ranks
/// @param locIndicesStarts contains the starting points for each rank in locIndicesAllRanks
/// @param locIndicesCounts contains the count of indices for each rank in locIndicesAllRanks
/// @param recNumsAllRanks same as locIndicesAllRanks except for local record numbers
void emulateRoundRobinDist(const int targetCommSize,
                           const std::vector<std::size_t> & sourceLocIndices,
                           const std::vector<std::size_t> & sourceRecNums,
                           std::vector<std::size_t> & locIndicesAllRanks,
                           std::vector<int> & locIndicesStarts,
                           std::vector<int> & locIndicesCounts,
                           std::vector<std::size_t> & recNumsAllRanks);

//--------------------------------------------------------------------------------
// Function definitions
//--------------------------------------------------------------------------------

//------------------------------------------------------------------------------------
std::string filePrepGroupName() { return std::string("_iodaFilePrepInfo"); }

//------------------------------------------------------------------------------------
void emulateRoundRobinDist(const int targetCommSize,
                           const std::vector<std::size_t> & sourceLocIndices,
                           const std::vector<std::size_t> & sourceRecNums,
                           std::vector<std::size_t> & locIndicesAllRanks,
                           std::vector<int> & locIndicesStarts,
                           std::vector<int> & locIndicesCounts,
                           std::vector<std::size_t> & recNumsAllRanks) {
    // In round robin the record numbers are doled out to the MPI task, where the
    // record number modulo communicator size denotes the destination rank number (ie, like
    // dealing cards).
    //
    // Also with round robin every MPI task gets a mutually exclusive set of locations
    // (ie, no overlap) which means the locIndicesAllRanks and recNumsAllRanks are
    // both of the same size as sourceLocIndices and sourceRecNums.
    //
    // Note that locIndicesStarts and locIndicesCounts are of size equal to the size
    // of the target communicator group.
    locIndicesAllRanks.resize(sourceLocIndices.size());
    locIndicesStarts.resize(targetCommSize, 0);
    locIndicesCounts.resize(targetCommSize, 0);
    recNumsAllRanks.resize(sourceLocIndices.size());

    // First determine the starts and counts since this can be done in a straight
    // forward manner. The record numbers go from 0 to n-1 so the number of records is
    // given by the max record number plus 1.
    for (std::size_t i = 0; i < sourceLocIndices.size(); ++i) {
        const int destRank = sourceRecNums[i] % targetCommSize;
        locIndicesCounts[destRank] += 1;
    }
    // Note locIndicesStarts[0] is already set to zero
    for (int i = 1; i < targetCommSize; ++i) {
        locIndicesStarts[i] = locIndicesStarts[i - 1] + locIndicesCounts[i - 1];
    }

    // Reorder locations and recNums by their destination rank
    std::vector<int> counters(targetCommSize, 0);
    for (std::size_t i = 0; i < locIndicesAllRanks.size(); ++i) {
        const int destRank = sourceRecNums[i] % targetCommSize;
        const int destIndex = locIndicesStarts[destRank] + counters[destRank];
        locIndicesAllRanks[destIndex] = sourceLocIndices[i];
        recNumsAllRanks[destIndex] = sourceRecNums[i];
        counters[destRank] += 1;
    }
}

//------------------------------------------------------------------------------------
void emulateMpiSplitComm(const int targetCommSize, const IoPoolGroupMap & rankGrouping,
                         std::vector<int> & assocAllRanks, std::vector<int> & ioPoolRanks) {
    // First generate the associated rank vector which shows the io pool rank that
    // every rank in the target commAll communicator group is associated with.
    assocAllRanks.resize(targetCommSize);
    ioPoolRanks.resize(targetCommSize);
    for (const auto & rankPair : rankGrouping) {
        const int poolRank = rankPair.first;
        assocAllRanks[poolRank] = poolRank;
        for (const auto & assocRankIndex : rankPair.second) {
            assocAllRanks[assocRankIndex] = poolRank;
        }
    }

    // Go through the associated rank vector and determine what the io pool rank numbers
    // are for each commAll rank. -1 means that this rank is not in the io pool.
    //
    // Note that the MPI split command is using the commAll rank number as a key so
    // the assigned pool ranks increase as the commAll rank numbers increase.
    int poolRank = 0;
    for (int i = 0; i < targetCommSize; ++i) {
        if (assocAllRanks[i] == i) {
            // On a pool rank
            ioPoolRanks[i] = poolRank;
            poolRank++;
        } else {
            // On a non-pool rank
            ioPoolRanks[i] = -1;
        }
    }
}

//------------------------------------------------------------------------------------
void emulateMpiDistribution(const std::string & distName, const bool emptyFile,
                            const int targetCommSize, const int targetPoolSize,
                            const IoPoolGroupMap & rankGrouping,
                            const std::vector<std::size_t> & sourceLocIndices,
                            const std::vector<std::size_t> & sourceRecNums,
                            std::vector<int> & assocAllRanks,
                            std::vector<int> & ioPoolRanks,
                            std::vector<std::size_t> & locIndicesAllRanks,
                            std::vector<int> & locIndicesStarts,
                            std::vector<int> & locIndicesCounts,
                            std::vector<std::size_t> & recNumsAllRanks) {
    // Check for supported distributions (by name)
    if (distName != "RoundRobin") {
        const std::string errMsg =
            std::string("emulateMpiDistribution: Unrecognized distribution name: ") +
            distName + std::string("\n    Supported distributions: RoundRobin");
        throw eckit::Exception(errMsg, Here());
    }

    // Expand the rankGrouping information into lists that describe the target
    // io pool structure.
    emulateMpiSplitComm(targetCommSize, rankGrouping, assocAllRanks, ioPoolRanks);

    // Emulate the mpi distibution. Generate the local location indices and local
    // record numbers for all ranks. Only supporting round robin for now, but putting
    // in if-else struct for when more distributions are added in later.
    if (distName == "RoundRobin") {
        emulateRoundRobinDist(targetCommSize, sourceLocIndices, sourceRecNums,
                              locIndicesAllRanks, locIndicesStarts,
                              locIndicesCounts, recNumsAllRanks);
    }
}

//--------------------------------------------------------------------------------
void setDistributionMap(const ReaderPoolBase & ioPool,
                        const std::vector<std::size_t> & localLocIndices,
                        const std::vector<std::pair<int, int>> & rankAssignment,
                        ReaderDistributionMap & distributionMap) {
    // Note that all of the exchange will be done using the "All" communicator, and
    // we are simply using the "Pool" communicator to identify if this rank is a
    // member of the io pool.
    int dataSize;
    distributionMap.clear();
    if (ioPool.commPool() != nullptr) {
        // On an io pool member, save your own local indices, then collect the local
        // source indices from all of the associated non io pool members.
        distributionMap[ioPool.commAll().rank()] = localLocIndices;
        for (auto & rankAssign : rankAssignment) {
            int fromRankNum = rankAssign.first;
            ioPool.commAll().receive(&dataSize, 1, fromRankNum, msgIsSize);
            distributionMap[fromRankNum].resize(dataSize);
            ioPool.commAll().receive(distributionMap[fromRankNum].data(), dataSize,
                                     fromRankNum, msgIsData);
        }
    } else {
        // On a non io pool member, need to send local source indices to the
        // associated io pool member. The rankAssignment structure should contain
        // only one rank.
        for (auto & rankAssign : rankAssignment) {
            int toRankNum = rankAssign.first;
            dataSize = localLocIndices.size();
            ioPool.commAll().send(&dataSize, 1, toRankNum, msgIsSize);
            ioPool.commAll().send(localLocIndices.data(), dataSize, toRankNum, msgIsData);
        }
    }
}

//--------------------------------------------------------------------------------
void readerGatherAssociatedRanks(const ReaderPoolBase & ioPool,
                                 std::vector<int> & assocAllRanks,
                                 std::vector<int> & ioPoolRanks,
                                 std::vector<std::string> & assocFileNames) {
    // First get the local associated rank. For the purposes of this function,
    // if you are on a rank that is in the io pool, your own rank number is the
    // associated rank. Otherwise, the associated rank is in the first (and only)
    // entry of your rankAssignment.
    int assocRank;
    int ioPoolRank;
    if (ioPool.commPool() != nullptr) {
        assocRank = ioPool.commAll().rank();
        ioPoolRank = ioPool.commPool()->rank();
    } else {
        assocRank = ioPool.rankAssignment()[0].first;
        ioPoolRank = -1;
    }
    assocAllRanks.resize(ioPool.commAll().size());
    ioPoolRanks.resize(ioPool.commAll().size());
    ioPool.commAll().allGather(assocRank, assocAllRanks.begin(), assocAllRanks.end());
    ioPool.commAll().allGather(ioPoolRank, ioPoolRanks.begin(), ioPoolRanks.end());

    // Gather up the associated new input file names.
    assocFileNames = std::vector<std::string>(1, ioPool.newInputFileName());
    oops::mpi::allGatherv(ioPool.commAll(), assocFileNames);
}

//--------------------------------------------------------------------------------
void readerGatherLocationInfo(const ReaderPoolBase & ioPool,
                              std::vector<std::size_t> & locIndicesAllRanks,
                              std::vector<int> & locIndicesStarts,
                              std::vector<int> & locIndicesCounts,
                              std::vector<std::size_t> & recNumsAllRanks) {
    // Gather the list of indices. This requires a variable length gather where the
    // lists of starts and counts are given to the MPI gatherv command.
    //
    // Gather up each rank's count of location indices
    const int numTasks = ioPool.commAll().size();
    const int myLocIndicesCount = ioPool.index().size();
    locIndicesCounts.resize(numTasks);
    ioPool.commAll().allGather(myLocIndicesCount,
                               locIndicesCounts.begin(), locIndicesCounts.end());

    // Calculate the starting point (in a variable gather of the location indices) of
    // each rank's vector of location indices. Then do a variable all gather of the
    // location indices.
    int recvSize = locIndicesCounts[0];
    locIndicesStarts.resize(numTasks);
    locIndicesStarts[0] = 0;
    for (int i = 1; i < numTasks; ++i) {
        locIndicesStarts[i] = locIndicesStarts[i - 1] + locIndicesCounts[i - 1];
        recvSize += locIndicesCounts[i];
    }
    locIndicesAllRanks.resize(recvSize);
    ioPool.commAll().allGatherv(ioPool.index().begin(), ioPool.index().end(),
                                locIndicesAllRanks.begin(), locIndicesCounts.data(),
                                locIndicesStarts.data());

    // The same start, count pattern for the location indices als applies
    // for the record numbers.
    recNumsAllRanks.resize(recvSize);
    ioPool.commAll().allGatherv(ioPool.recnums().begin(), ioPool.recnums().end(),
                                recNumsAllRanks.begin(), locIndicesCounts.data(),
                                locIndicesStarts.data());
}

//--------------------------------------------------------------------------------
void readerSetFileSelection(const int allRank,
                            const std::vector<int> & assocAllRanks,
                            const std::vector<std::size_t> & locIndicesAllRanks,
                            const std::vector<int> & locIndicesStarts,
                            const std::vector<int> & locIndicesCounts,
                            const std::vector<std::size_t> & recNumsAllRanks,
                            std::vector<std::size_t> & indices,
                            std::vector<std::size_t> & recnums,
                            std::vector<int> & destAllRanks,
                            std::vector<int> & starts,
                            std::vector<int> & counts) {
    // Walk though the assocAllRanks and use the entries matching allRank to pull
    // out the indices associated with allRank. Generate the start, count values as
    // you go. Note the algorithm below is not very runtime efficient (eg. vector
    // push_back calls) and it is relying on the io pool not getting very
    // big (ie, 10s of ranks at the most).
    int start = 0;
    for (std::size_t i = 0; i < assocAllRanks.size(); ++i) {
        if (assocAllRanks[i] == allRank) {
            // Attach the entries in locIndices* to the output vectors.
            const int inputStart = locIndicesStarts[i];
            const int inputCount = locIndicesCounts[i];
            indices.insert(indices.end(), locIndicesAllRanks.begin() + inputStart,
                           locIndicesAllRanks.begin() + inputStart + inputCount);
            recnums.insert(recnums.end(), recNumsAllRanks.begin() + inputStart,
                           recNumsAllRanks.begin() + inputStart + inputCount);
            std::vector<int> dest(inputCount, i);
            destAllRanks.insert(destAllRanks.end(), dest.begin(), dest.end());
            starts.push_back(start);
            counts.push_back(inputCount);
            start += inputCount;
        }
    }
}

//--------------------------------------------------------------------------------
void readerWriteInputFileMpiMapping(const Group & srcGroup,
                                    const std::vector<std::size_t> & indices,
                                    const std::vector<std::size_t> & recnums,
                                    const std::vector<int> & destAllRanks,
                                    Group & destGroup) {
    ASSERT(indices.size() == destAllRanks.size());
    const int nlocs = indices.size();

    // Create the Location dimension
    VariableCreationParameters int64Params = VariableCreationParameters::defaults<int64_t>();
    int64Params.setFillValue<int64_t>(util::missingValue<int64_t>());
    int64Params.noCompress();
    Variable destLocVar = destGroup.vars.create<int64_t>(
                          "Location", { nlocs }, { ioda::Unlimited }, int64Params);
    destLocVar.setIsDimensionScale("Location");
    Variable srcLocVar = srcGroup.vars.open("Location");

    // Create the recordNumbers and destAllRanks variable in the top level group.
    VariableCreationParameters intParams = VariableCreationParameters::defaults<int>();
    intParams.setFillValue<int>(util::missingValue<int>());
    intParams.noCompress();
    std::string varName = filePrepGroupName() + std::string("/destinationRank");
    Variable destRankVar = destGroup.vars.createWithScales<int>(
                           varName, { destLocVar }, intParams);
    varName = filePrepGroupName() + std::string("/recordNumbers");
    Variable recNumVar = destGroup.vars.createWithScales<int64_t>(
                         varName, { destLocVar }, int64Params);

    // Only write out the values if nlocs > zero
    if (nlocs > 0) {
        // Location
        // Conversion from size_t to int64_t should be safe. Only unsafe for values greater
        // than ~1/2 the max size_t value.
        std::vector<int64_t> destInt64Values(indices.begin(), indices.end());
        destLocVar.write<int64_t>(destInt64Values);

        // destinationRank
        destRankVar.write<int>(destAllRanks);

        // recordNumbers
        destInt64Values.assign(recnums.begin(), recnums.end());
        recNumVar.write<int64_t>(destInt64Values);
    }
}

//--------------------------------------------------------------------------------
void readerWriteInputFilePreparedVars(const Group & srcGroup,
                                      const std::vector<std::size_t> & indices,
                                      const std::vector<int64_t> & dtimeValues,
                                      const std::string & dtimeEpoch,
                                      const std::vector<float> & lonValues,
                                      const std::vector<float> & latValues,
                                      Group & destGroup) {
    // Open the Location dimension variable. All of these variables are 1D MetaData variables
    // that are dimensioned by Location.
    Variable destLocVar = destGroup.vars.open("Location");

    const int destNlocs = indices.size();

    // dateTime
    VariableCreationParameters int64Params = VariableCreationParameters::defaults<int64_t>();
    int64Params.setFillValue<int64_t>(util::missingValue<int64_t>());
    int64Params.noCompress();
    Variable dateTimeVar = destGroup.vars.createWithScales<int64_t>(
                           "MetaData/dateTime", { destLocVar }, int64Params);
    dateTimeVar.atts.add<std::string>("units", dtimeEpoch);

    // longitude
    VariableCreationParameters floatParams = VariableCreationParameters::defaults<float>();
    floatParams.setFillValue<float>(util::missingValue<float>());
    floatParams.noCompress();
    Variable destLonVar = destGroup.vars.createWithScales<float>(
                          "MetaData/longitude", { destLocVar }, floatParams);
    if (srcGroup.vars.exists("MetaData/longitude")) {
        Variable srcLonVar = srcGroup.vars.open("MetaData/longitude");
        copyAttributes(srcLonVar.atts, destLonVar.atts);
    }

    // latitude
    Variable destLatVar = destGroup.vars.createWithScales<float>(
                          "MetaData/latitude", { destLocVar }, floatParams);
    if (srcGroup.vars.exists("MetaData/latitude")) {
        Variable srcLatVar = srcGroup.vars.open("MetaData/latitude");
        copyAttributes(srcLatVar.atts, destLatVar.atts);
    }

    // Only write out the data when destNlocs > zero
    if (destNlocs > 0) {
        // Allocate buffers for variable data selection
        std::vector<int64_t> destInt64Values(destNlocs);
        std::vector<float> destFloatValues(destNlocs);

        // dateTime
        selectVarValues<int64_t>(dtimeValues, indices, 1, { destNlocs }, destInt64Values);
        dateTimeVar.write<int64_t>(destInt64Values);

        // longitude
        selectVarValues<float>(lonValues, indices, 1, { destNlocs }, destFloatValues);
        destLonVar.write<float>(destFloatValues);

        // latitude
        selectVarValues<float>(latValues, indices, 1, { destNlocs }, destFloatValues);
        destLatVar.write<float>(destFloatValues);
    }
}

//--------------------------------------------------------------------------------
void readerCreateInputFileVariables(const VarUtils::Vec_Named_Variable & dimVarList,
                                    const VarUtils::VarDimMap & dimsAttachedToVars,
                                    Group & destGroup) {
    // Create dimensions according to those from the original input file.
    // Note that the Location variable has already been created.
    for (const auto & dimNamedVar : dimVarList) {
        std::string dimName = dimNamedVar.name;
        if (dimName == "Location") {
            continue;
        }
        oops::Log::trace() << "readerCreateInputFileVariables: creating: "
                           << dimName << std::endl;

        // Create the varible, mark as dimension, and copy the attributes
        Variable srcDimVar = dimNamedVar.var;
        Dimensions_t dimSize = srcDimVar.getDimensions().dimsCur[0];
        Variable destDimVar;
        VarUtils::forAnySupportedVariableType(
            srcDimVar,
            [&](auto typeDiscriminator) {
                typedef decltype(typeDiscriminator) T;
                VariableCreationParameters params = VariableCreationParameters::defaults<T>();
                params.setFillValue<T>(getMissingValue<T>());
                // Don't want compression in the memory image.
                params.noCompress();
                destDimVar = destGroup.vars
                    .create<T>(dimName, { dimSize }, { dimSize }, params)
                    .setIsDimensionScale(dimName);
            },
            VarUtils::ThrowIfVariableIsOfUnsupportedType(dimName));
        copyAttributes(srcDimVar.atts, destDimVar.atts);
    }

    // Create the regular variables according to those from the original input file.
    // Note that dateTime, latitude, longitude have already been created.
    // The old date time names can show up and we want to ignore those too.
    for (const auto & varObject : dimsAttachedToVars) {
        std::string varName = varObject.first.name;
        if ((varName == "MetaData/dateTime") || (varName == "MetaData/datetime") ||
            (varName == "MetaData/time") || (varName == "MetaData/longitude") ||
            (varName == "MetaData/latitude")) {
            continue;
        }
        oops::Log::trace() << "readerCreateInputFileVariables: creating: "
                           << varName << std::endl;

        // Create a list of the dimensions to attach to the variable.
        std::vector<Variable> dimVars;
        for (const auto & dimNamedVar : varObject.second) {
            std::string dimName = dimNamedVar.name;
            dimVars.push_back(destGroup.vars.open(dimName));
        }

        // Create the variable and copy the attributes
        Variable srcVar = varObject.first.var;
        Variable destVar;
        VarUtils::forAnySupportedVariableType(
            srcVar,
            [&](auto typeDiscriminator) {
                typedef decltype(typeDiscriminator) T;
                VariableCreationParameters params = VariableCreationParameters::defaults<T>();
                params.setFillValue<T>(getMissingValue<T>());
                // Don't want compression in the memory image.
                params.noCompress();
                destVar = destGroup.vars.createWithScales<T>(varName, dimVars, params);
            },
            VarUtils::ThrowIfVariableIsOfUnsupportedType(varName));
        copyAttributes(srcVar.atts, destVar.atts);
    }
}

//--------------------------------------------------------------------------------
void getMaxNumElementsFromVarLists(const VarUtils::Vec_Named_Variable & dimVarList,
                                   const VarUtils::VarDimMap & dimsAttachedToVars,
                                   Dimensions_t & maxNumElements, Dimensions_t & nlocs) {
    maxNumElements = 0;
    nlocs = 0;
    // check dimension sizes
    for (const auto & dimNamedVar : dimVarList) {
        Dimensions_t numElements = dimNamedVar.var.getDimensions().numElements;
        if (numElements > maxNumElements) {
            maxNumElements = numElements;
        }
        if (dimNamedVar.name == "Location") {
            nlocs = numElements;
        }
    }
    // check var sizes
    for (const auto & varObject : dimsAttachedToVars) {
        Dimensions_t numElements = varObject.first.var.getDimensions().numElements;
        if (numElements > maxNumElements) {
            maxNumElements = numElements;
        }
    }
}

//--------------------------------------------------------------------------------
void getMaxNumElementsFromGroup(const Group & group,
                                Dimensions_t & maxNumElements, Dimensions_t & nlocs) {
    maxNumElements = 0;
    nlocs = 0;
    for (const auto & varName : group.listObjects<ObjectType::Variable>(true)) {
        Dimensions_t numElements = group.vars.open(varName).getDimensions().numElements;
        if (numElements > maxNumElements) {
            maxNumElements = numElements;
        }
        if (varName == "Location") {
            nlocs = numElements;
        }
    }
}

//--------------------------------------------------------------------------------
void readerInputFileTransferVarData(const ReaderPoolBase & ioPool,
                                    const VarUtils::Vec_Named_Variable & dimVarList,
                                    const VarUtils::VarDimMap & dimsAttachedToVars,
                                    const std::vector<std::size_t> & indices,
                                    Group & destGroup) {
    // Allocate two generic (vector of char) memory buffers, one for holding the source
    // variable data, the other for holding the destination variable data. We need to
    // avoid repeated allocations and deallocations to mitigate memory fragmentation so
    // we want to make sure we allocate enough space. For that we need to know the maximum
    // number of elements in all of the variables and the maximum data type size (in bytes).
    // Note that the getMaxNumElements* functions are also used to set srcNlocs and destNlocs.
    Dimensions_t srcNlocs;
    Dimensions_t destNlocs;
    Dimensions_t srcMaxNumElements;
    Dimensions_t destMaxNumElements;
    getMaxNumElementsFromVarLists(dimVarList, dimsAttachedToVars, srcMaxNumElements, srcNlocs);
    getMaxNumElementsFromGroup(destGroup, destMaxNumElements, destNlocs);
    Dimensions_t maxDataTypeSize = getMaxDataTypeSize();
    std::vector<char> srcBuffer(srcMaxNumElements * maxDataTypeSize);
    std::vector<char> destBuffer(destMaxNumElements * maxDataTypeSize);

    // Note that the Location variable has been taken care of already.
    for (const auto & dimNamedVar : dimVarList) {
        std::string dimName = dimNamedVar.name;
        if (dimName == "Location") {
            continue;
        }

        // All dimensions besides Location (which we are skipping) need to have their
        // entire contents transferred to the destination group (ie, no selection).
        // No need to transfer any data if numElements is zero. This also helps with
        // supporting the case of an empty source file.
        // Note that dimNamedVar.var is the source variable.
        // Fifth argument to readerSaveDestVarLocal is doLocSelection which is always
        // false in this case.
        Variable destDimVar = destGroup.vars.open(dimName);
        if (destDimVar.getDimensions().numElements > 0) {
            readerLoadSourceVarReplaceFill(ioPool, dimNamedVar.var, dimName, srcBuffer);
            readerSaveDestVarLocal(dimName, srcBuffer, indices, destNlocs, false,
                                   destBuffer, destDimVar);
        }
    }

    // Note that dateTime, latitude, longitude have already had their data transferred.
    // The old date time names can show up and we want to ignore those too.
    for (const auto & varObject : dimsAttachedToVars) {
        std::string varName = varObject.first.name;
        if ((varName == "MetaData/dateTime") || (varName == "MetaData/datetime") ||
            (varName == "MetaData/time") || (varName == "MetaData/longitude") ||
            (varName == "MetaData/latitude")) {
            continue;
        }

        // A variable that potentially needs location selection will have its
        // first dimension be Location. That is why the firstDimName is passed into
        // the setDoLocSelection function.
        const std::string firstDimName = varObject.second[0].name;
        const bool doLocSelection = setDoLocSelection(varName, firstDimName);

        // Transfer the variable data. Skip the transfer if the destination variable
        // has zero elements. Saves some needless function calls, and helps support
        // the case of an empty source file.
        Variable destVar = destGroup.vars.open(varName);
        if (destVar.getDimensions().numElements > 0) {
            readerLoadSourceVarReplaceFill(ioPool, varObject.first.var, varName, srcBuffer);
            readerSaveDestVarLocal(varName, srcBuffer, indices, destNlocs, doLocSelection,
                                   destBuffer, destVar);
        }
    }
}

//--------------------------------------------------------------------------------
void readerBuildAssocInputFile(const ReaderPoolBase & ioPool, const Group & srcGroup,
                               const int allRank, const int poolRank,
                               const std::string & inputFileName,
                               const std::vector<std::size_t> & indices,
                               const std::vector<std::size_t> & recnums,
                               const std::vector<int> & destAllRanks,
                               const std::vector<int> & starts,
                               const std::vector<int> & counts,
                               const std::vector<int64_t> & dtimeValues,
                               const std::string & dtimeEpoch,
                               const std::vector<float> & lonValues,
                               const std::vector<float> & latValues) {
    oops::Log::trace() << "readerBuildAssocInputFile: inputFileName: "
                       << inputFileName << std::endl;
    // Open up an hdf5 writer backend and transfer the selected data into the
    // output file. We need to create a new eckit configuration for the writer
    // engine factory.
    // Third and fourth arguments to constructFileWriterFromConfig are
    // "write multiple files" and "is parallel" respectively. We want
    // "write multiple files" to be false since we are tagging on the io pool
    // rank above.
    eckit::LocalConfiguration engineConfig =
        Engines::constructFileBackendConfig("hdf5", inputFileName);
    std::unique_ptr<Engines::WriterBase> writerEngine =
        Engines::constructFileWriterFromConfig(ioPool.commAll(), ioPool.commTime(),
                                               false, false, engineConfig);
    Group destGroup = writerEngine->getObsGroup();

    // Copy the source group hierarchical structure (all subgroups and group attributes)
    copyGroupStructure(srcGroup, destGroup);

    // Write out the mpi mapping data held in indices, recnums and destAllRanks. Place
    // these variables in a special group in the output file.
    // Then write out the prepared variables (dateTime, latitude, longitude)
    const ioda::Group filePrepGroup = destGroup.create(filePrepGroupName());
    readerWriteInputFileMpiMapping(srcGroup, indices, recnums, destAllRanks, destGroup);
    readerWriteInputFilePreparedVars(srcGroup, indices, dtimeValues, dtimeEpoch,
                                     lonValues, latValues, destGroup);

    // Collect, from the source group, variable lists and dimension mappings
    VarUtils::Vec_Named_Variable regularVarList;
    VarUtils::Vec_Named_Variable dimVarList;
    VarUtils::VarDimMap dimsAttachedToVars;
    Dimensions_t maxVarSize0;  // unused in this function
    VarUtils::collectVarDimInfo(srcGroup, regularVarList, dimVarList,
                                dimsAttachedToVars, maxVarSize0);

    // Create the remaining dimensions and variables. This will place everything in
    // the new input file except for the dimension and variable data values.
    readerCreateInputFileVariables(dimVarList, dimsAttachedToVars, destGroup);

    // Transfer the variable data to the destination group
    readerInputFileTransferVarData(ioPool, dimVarList, dimsAttachedToVars, indices, destGroup);
}

//--------------------------------------------------------------------------------
void readerBuildPrepInfoFile(const ReaderPoolBase & ioPool,
                             const int targetCommAllSize,
                             const int targetCommPoolSize,
                             const std::vector<int> & allNlocs,
                             const std::vector<int> & ioPoolRanks,
                             const std::vector<int> & assocRanks) {
    // Need to form the name of the file which is based on the path and name of the
    // prepared input files. The newInputFileName from the ioPool already has the
    // rank number suffix attached. Want to replace that suffix with "_prep_file_info"
    // to form the name of the prep info file.
    const std::string prepInfoFileName = ioPool.prepInfoFileName();

    // Open up an hdf5 writer backend and transfer the prep info data into the
    // output file. We need to create a new eckit configuration for the writer
    // engine factory.
    // Third and fourth arguments to constructFileWriterFromConfig are
    // "write multiple files" and "is parallel" respectively. We want
    // "write multiple files" to be false since we are tagging on the io pool
    // rank above.
    eckit::LocalConfiguration engineConfig =
        Engines::constructFileBackendConfig("hdf5", prepInfoFileName);
    std::unique_ptr<Engines::WriterBase> writerEngine =
        Engines::constructFileWriterFromConfig(ioPool.commAll(), ioPool.commTime(),
                                               false, false, engineConfig);
    Group destGroup = writerEngine->getObsGroup();

    // Add global attributes containing global information from the source file
    readerAddSupplementalAttributes(ioPool, targetCommAllSize, targetCommPoolSize, destGroup);

    // Add mpi and io pool related information
    // Create the Rank dimension
    const int numRanks = allNlocs.size();
    VariableCreationParameters intParams = VariableCreationParameters::defaults<int>();
    intParams.setFillValue<int>(util::missingValue<int>());
    intParams.noCompress();
    Variable rankVar = destGroup.vars.create<int>(
                       "Rank", { numRanks }, { numRanks }, intParams);
    rankVar.setIsDimensionScale("Rank");
    std::vector<int> rankNumbers(numRanks);
    std::iota(rankNumbers.begin(), rankNumbers.end(), 0);
    rankVar.write<int>(rankNumbers);

    // nlocs data
    destGroup.vars
        .createWithScales<int>("numberLocations", { rankVar }, intParams)
        .write(allNlocs);

    // rank allocation for the io pool that is consistent with the input file set
    destGroup.vars
        .createWithScales<int>("ioPoolRanks", { rankVar }, intParams)
        .write(ioPoolRanks);

    // association between pool member and non pool member ranks
    destGroup.vars
        .createWithScales<int>("rankAssociation", { rankVar }, intParams)
        .write(assocRanks);

    oops::Log::info() << "readerBuildPrepInfoFile: created prep info file: "
                      << prepInfoFileName << std::endl;
}

//--------------------------------------------------------------------------------
void readerBuildInputFiles(const ReaderPoolBase & ioPool,
                           const int targetCommAllSize,
                           const int targetCommPoolSize,
                           const Group & srcGroup,
                           const std::vector<int> & assocAllRanks,
                           const std::vector<int> & ioPoolRanks,
                           const std::vector<std::string> & assocFileNames,
                           const std::vector<std::size_t> & locIndicesAllRanks,
                           const std::vector<int> & locIndicesStarts,
                           const std::vector<int> & locIndicesCounts,
                           const std::vector<std::size_t> & recNumsAllRanks,
                           const std::vector<int64_t> & dtimeValues,
                           const std::string & dtimeEpoch,
                           const std::vector<float> & lonValues,
                           const std::vector<float> & latValues) {
    // Single file that supplements the input file set with global stats from the
    // source file, and mpi, ioPool related information. Note that locIndicesCounts
    // holds the nlocs value for each rank in the commAll communicator group.
    readerBuildPrepInfoFile(ioPool, targetCommAllSize, targetCommPoolSize,
                            locIndicesCounts, ioPoolRanks, assocAllRanks);

    // Identify which ranks, from the commAll communicator group, are io pool members.
    // These are the unique values in assocAllRanks.
    std::set<int> ioPoolMembers(assocAllRanks.begin(), assocAllRanks.end());
    for (const auto & i : ioPoolMembers) {
        // For this io pool member, record the io pool rank (for the file suffix),
        // and the list of indices that go into the associated file (with the
        // corresponding start, count values).
        int allRank = i;
        int poolRank = ioPoolRanks[i];
        const std::string inputFileName = assocFileNames[i];
        std::vector<int> starts;
        std::vector<int> counts;
        std::vector<std::size_t> indices;
        std::vector<std::size_t> recnums;
        std::vector<int> destAllRanks;
        readerSetFileSelection(allRank, assocAllRanks, locIndicesAllRanks, locIndicesStarts,
            locIndicesCounts, recNumsAllRanks, indices, recnums, destAllRanks, starts, counts);

        // Create the associate file, and record it for subsequent removal
        readerBuildAssocInputFile(ioPool, srcGroup, allRank, poolRank, inputFileName,
                                  indices, recnums, destAllRanks, starts, counts,
                                  dtimeValues, dtimeEpoch, lonValues, latValues);
        oops::Log::info() << "readerBuildInputFiles: created new input file: "
                          << inputFileName << std::endl;
    }
}

//--------------------------------------------------------------------------------
void readerAddSupplementalAttributes(const ReaderPoolBase & ioPool,
                                     const int targetCommAllSize,
                                     const int targetCommPoolSize,
                                     ioda::Group & destGroup) {
    // Add in information about the MPI communicator sizes
    destGroup.atts.add<int>("mpiCommAllSize", targetCommAllSize);
    destGroup.atts.add<int>("mpiCommPoolSize", targetCommPoolSize);

    // Add in location information about the original source file.
    destGroup.atts.add<int>("globalNlocs", ioPool.globalNlocs());
    destGroup.atts.add<int>("sourceNlocs", ioPool.sourceNlocs());
    destGroup.atts.add<int>("sourceNlocsInsideTimeWindow",
                            ioPool.sourceNlocsInsideTimeWindow());
    destGroup.atts.add<int>("sourceNlocsOutsideTimeWindow",
                            ioPool.sourceNlocsOutsideTimeWindow());
    destGroup.atts.add<int>("sourceNlocsRejectQC", ioPool.sourceNlocsRejectQC());

    // date time epoch value
    destGroup.atts.add<std::string>("dtimeEpoch", ioPool.dtimeEpoch());
}

//--------------------------------------------------------------------------------
void readerRemoveFilePrepGroup(VarUtils::Vec_Named_Variable & varList,
                               VarUtils::Vec_Named_Variable & dimVarList,
                               VarUtils::VarDimMap & dimsAttachedToVars) {
    // Go through each list and remove the variable entries that contain the
    // group name given in filePrepGroupName

    // dimension variables
    auto dimPos = dimVarList.begin();
    while (dimPos != dimVarList.end()) {
        if (dimPos->name.find(filePrepGroupName()) != std::string::npos) {
            dimVarList.erase(dimPos);
        } else {
            ++dimPos;
        }
    }

    // non dimension variables
    auto varPos = varList.begin();
    while (varPos != varList.end()) {
        if (varPos->name.find(filePrepGroupName()) != std::string::npos) {
            if (dimsAttachedToVars.find(*varPos) != dimsAttachedToVars.end()) {
                dimsAttachedToVars.erase(*varPos);
            }
            varList.erase(varPos);
        } else {
            ++varPos;
        }
    }
}

//--------------------------------------------------------------------------------
void readerSerializeGroupStructure(const ReaderPoolBase & ioPool,
                                   const ioda::Group & fileGroup,
                                   const bool emptyFile,
                                   std::string & groupStructureYaml) {
    // Have the pool member query the file to get the group structure, then
    // serialize to yaml into a string (using a stringstream) and then
    // use MPI send/receive to distribute the yaml string to the assigned ranks.
    //
    // If we have an empty file (source nlocs == zero), then only list out the
    // single dimension Location. Otherwise inspect the input file and dump
    // out according to what is found in the input file.
    if (ioPool.commPool() != nullptr) {
        // describe the group structure and send it to the assigned ranks
        groupStructureYaml = serializeGroupStructure(fileGroup, emptyFile);
        for (auto & rankAssign : ioPool.rankAssignment()) {
            oops::mpi::sendString(ioPool.commAll(), groupStructureYaml, rankAssign.first);
        }
    } else {
        // On a non pool task
        for (auto & rankAssign : ioPool.rankAssignment()) {
            oops::mpi::receiveString(ioPool.commAll(), groupStructureYaml, rankAssign.first);
        }
    }
}

//--------------------------------------------------------------------------------
std::string serializeGroupStructure(const ioda::Group & fileGroup, const bool emptyFile) {
    std::stringstream yamlStream;
    if (emptyFile) {
        // list out the one dimension (Location) of zero size.
        yamlStream << "dimensions:" << std::endl
                   << constants::indent4 << "- dimension:" << std::endl
                   << constants::indent8 << "name: Location" << std::endl
                   << constants::indent8 << "data type: int" << std::endl
                   << constants::indent8 << "size: 0" << std::endl;
    } else {
        // First describe the group structure, list out group names and attributes
        // associated with those groups.

        // Top level group attributes
        AttrUtils::listAttributesAsYaml(fileGroup.atts, constants::indent0, yamlStream);

        const auto groupObjects = fileGroup.listObjects(ObjectType::Group, true);
        yamlStream << "groups:" << std::endl;
        for (const auto & groupName : groupObjects.at(ObjectType::Group)) {
            // Skip over the special file preparation group info
            if (groupName == filePrepGroupName()) {
                continue;
            }
            yamlStream << constants::indent4 << "- group:" << std::endl
                       << constants::indent8 << "name: " << groupName << std::endl;
            // subgroup attributes
            AttrUtils::listAttributesAsYaml(fileGroup.open(groupName).atts,
                                            constants::indent8, yamlStream);
        }

        // query fileGroup for variable lists and dimension mappings
        VarUtils::Vec_Named_Variable regularVarList;
        VarUtils::Vec_Named_Variable dimVarList;
        VarUtils::VarDimMap dimsAttachedToVars;
        Dimensions_t maxVarSize0;  // unused in this function
        VarUtils::collectVarDimInfo(fileGroup, regularVarList, dimVarList,
                                    dimsAttachedToVars, maxVarSize0);

        // Remove the special file preparation info group
        readerRemoveFilePrepGroup(regularVarList, dimVarList, dimsAttachedToVars);

        // List out dimension variables (these all belong in the top level group).
        yamlStream << "dimensions:" << std::endl;
        VarUtils::listDimensionsAsYaml(dimVarList, constants::indent4, yamlStream);

        // List out regular variables.
        yamlStream << "variables:" << std::endl;
        VarUtils::listVariablesAsYaml(regularVarList, dimsAttachedToVars,
                                      constants::indent4, yamlStream);
    }

    // convert the stream to a string
    return yamlStream.str();
}

//--------------------------------------------------------------------------------
void readerDefineYamlAnchors(const ReaderPoolBase & ioPool,
                             std::string & groupStructureYaml) {
    std::stringstream yamlStream;
    yamlStream << "definitions:" << std::endl;

    // Anchor for number of locations: &numLocations
    // Each MPI task has its own number of locations. The input yaml has an
    // alias (*numLocations) in its definition, and this routine will add the
    // anchor (&numLocations) that goes with that alias. This way the number of
    // locations can change on a task-by-task basis.
    yamlStream << constants::indent4 << "number locations: &numLocations "
               << ioPool.nlocs() << std::endl;

    // Anchor for the dateTime epoch value: &dtimeEpoch
    yamlStream << constants::indent4 << "dtime epoch: &dtimeEpoch \""
               << ioPool.dtimeEpoch() << "\"" << std::endl;

    // prepend the definitions section with the anchors to the group structure YAML
    groupStructureYaml = yamlStream.str() + groupStructureYaml;
}

//--------------------------------------------------------------------------------
void readerDeserializeGroupStructure(const ReaderPoolBase & ioPool, ioda::Group & memGroup,
                                     const std::string & groupStructureYaml,
                                     bool overwrite) {
    // Deserialize the yaml string into an eckit YAML configuration object. Then
    // walk through that structure building the structure as you go.
    const eckit::YAMLConfiguration config(groupStructureYaml);

    // create the top level group attributes from the "attributes" section
    std::vector<eckit::LocalConfiguration> attrConfigs;
    config.get("attributes", attrConfigs);
    AttrUtils::createAttributesFromConfig(memGroup.atts, attrConfigs, overwrite);

    // create the sub groups from the "groups" section
    std::vector<eckit::LocalConfiguration> groupConfigs;
    config.get("groups", groupConfigs);
    for (size_t i = 0; i < groupConfigs.size(); ++i) {
        const std::string groupName = groupConfigs[i].getString("group.name");
        Group subGroup = memGroup.create(groupName);
        attrConfigs.clear();
        groupConfigs[i].get("group.attributes", attrConfigs);
        AttrUtils::createAttributesFromConfig(subGroup.atts, attrConfigs, overwrite);
    }

    // create dimensions from the "dimensions" section
    std::vector<eckit::LocalConfiguration> dimConfigs;
    config.get("dimensions", dimConfigs);
    VarUtils::createDimensionsFromConfig(memGroup.vars, dimConfigs, ioPool.globalNlocs(),
                                         overwrite);

    // create variables from the "variables" section
    std::vector<eckit::LocalConfiguration> varConfigs;
    config.get("variables", varConfigs);
    VarUtils::createVariablesFromConfig(memGroup.vars, varConfigs, ioPool.globalNlocs(), overwrite);
}

//--------------------------------------------------------------------------------
void readerCopyGroupStructure(const ReaderPoolBase & ioPool,
                              const ioda::Group & fileGroup, const bool emptyFile,
                              ioda::Group & memGroup, std::string & groupStructureYaml) {
    // Serialize into a string containing YAML the structure of the fileGroup, and
    // use MPI send/receive to transfer the YAML string to all the assigned tasks.
    readerSerializeGroupStructure(ioPool, fileGroup, emptyFile, groupStructureYaml);

    // Each task has its own number of locations which is set by the initialize step
    // prior to this call.
    readerDefineYamlAnchors(ioPool, groupStructureYaml);

    // Deserialize the YAML string into a constructed group structure in the memGroup
    readerDeserializeGroupStructure(ioPool, memGroup, groupStructureYaml);
}

//------------------------------------------------------------------------------------
void recordDimSizes(const eckit::YAMLConfiguration & config,
                    std::map<std::string, ioda::Dimensions_t> & dimSizes) {
    // Create a map with the dimension name as the key and dimension size as the value
    std::vector<eckit::LocalConfiguration> dimConfigs;
    config.get("dimensions", dimConfigs);
    for (std::size_t i = 0; i < dimConfigs.size(); ++i) {
        const std::string dimName = dimConfigs[i].getString("dimension.name");
        const ioda::Dimensions_t dimSize = dimConfigs[i].getLong("dimension.size");
        dimSizes[dimName] = dimSize;
    }
}

//------------------------------------------------------------------------------------
ioda::Dimensions_t maxDimSize(const std::map<std::string, ioda::Dimensions_t> & dimSizes) {
    ioda::Dimensions_t maxSize = 0;
    for (const auto & dimPair : dimSizes) {
        if (dimPair.second > maxSize) {
            maxSize = dimPair.second;
        }
    }
    return maxSize;
}

//------------------------------------------------------------------------------------
ioda::Dimensions_t calcSourceMaxElements(const ReaderPoolBase & ioPool,
                                         const std::size_t sourceNlocs,
                                         const eckit::YAMLConfiguration & config) {
    // Record the dimension sizes in the config, then look up which dimensions are
    // attached to each variable to get the total number of elements for that variable.
    std::map<std::string, ioda::Dimensions_t> dimSizes;
    recordDimSizes(config, dimSizes);

    // Walk through the variables and get the max number of elements. Use the source nlocs
    // value instead of the size of the Location dimension for calculating sourceMaxElements.
    // Note that the entry in for "Location" in dimSizes will be the local nlocs, which can
    // be smaller than the nlocs from the source (input file).
    //
    // We want sourceMaxElements to be zero when on a non-pool member
    // since the associated srcBuffer will not be used.
    ioda::Dimensions_t sourceMaxElements = 0;
    if (ioPool.commPool() != nullptr) {
        dimSizes["Location"] = sourceNlocs;       // override as noted above
        // Set sourceMaxElements after adjusting the Location dimension size
        sourceMaxElements = maxDimSize(dimSizes);
        std::vector<eckit::LocalConfiguration> varConfigs;
        config.get("variables", varConfigs);
        for (std::size_t i = 0; i < varConfigs.size(); ++i) {
            std::vector<std::string> dimNames =
                varConfigs[i].getStringVector("variable.dimensions");
            // Number of elements is the product of all the dimension sizes
            ioda::Dimensions_t numSourceElements = 1;
            for (std::size_t j = 0; j < dimNames.size(); ++j) {
                numSourceElements *= dimSizes.at(dimNames[j]);
            }
            if (numSourceElements > sourceMaxElements) {
                sourceMaxElements = numSourceElements;
            }
        }
    }
    return sourceMaxElements;
}

//------------------------------------------------------------------------------------
ioda::Dimensions_t calcDestMaxElements(const ReaderPoolBase & ioPool,
                                       const eckit::YAMLConfiguration & config) {
    // Record the dimension sizes in the config, then look up which dimensions are
    // attached to each variable to get the total number of elements for that variable.
    std::map<std::string, ioda::Dimensions_t> dimSizes;
    recordDimSizes(config, dimSizes);

    // When on a pool member, you have to have enough space in your destBuffer to be able
    // to send to your own obs space as well as your assigned ranks. In this case set
    // the destMaxElements based on the max of the nlocs for yourself and all of
    // your assigned ranks. Note that the rankAssignment member of ioPool contains the
    // nlocs of your assigned ranks.
    //
    // When on a non-pool member, you only need to have enough space in your destBuffer
    // to be able to receive from your assigned pool member. In this case set the
    // destMaxElements based on your own nlocs (which is the entry in the dimSizes map).
    if (ioPool.commPool() != nullptr) {
        ioda::Dimensions_t maxNlocs = dimSizes.at("Location");
        for (auto & rankAssign : ioPool.rankAssignment()) {
            if (rankAssign.second > maxNlocs) {
                maxNlocs = rankAssign.second;
            }
        }
        dimSizes["Location"] = maxNlocs;
    }

    // Set destMaxElements after adjusting the Location dimension size
    ioda::Dimensions_t destMaxElements = maxDimSize(dimSizes);
    std::vector<eckit::LocalConfiguration> varConfigs;
    config.get("variables", varConfigs);
    for (std::size_t i = 0; i < varConfigs.size(); ++i) {
        const std::vector<std::string> dimNames =
            varConfigs[i].getStringVector("variable.dimensions");
        ioda::Dimensions_t numDestElements = 1;
        // Number of elements is the product of all the dimension sizes
        for (std::size_t j = 0; j < dimNames.size(); ++j) {
            numDestElements *= dimSizes.at(dimNames[j]);
        }
        if (numDestElements > destMaxElements) {
            destMaxElements = numDestElements;
        }
    }
    return destMaxElements;
}

//------------------------------------------------------------------------------------
int findMaxStringLength(std::vector<char> & destBuffer, const int numStrings) {
    // destBuff holds a series of char * pointers upon entry. Find the maximum string length
    // using a string span placed over the destBuff. Then use that maximum string length
    // to allocate a char array large enough to hold all of the strings.
    const gsl::span<char *> stringSpan(
        reinterpret_cast<char **>(destBuffer.data()), numStrings);
    int maxStringLength = 0;
    for (const auto & stringElement : stringSpan) {
        if (static_cast<int>(strlen(stringElement)) > maxStringLength) {
            maxStringLength = strlen(stringElement);
        }
    }
    return maxStringLength;
}

//------------------------------------------------------------------------------------
void packStringsIntoCharArray(std::vector<char> & destBuffer,
                              const std::vector<int> charArrayShape,
                              std::vector<char> & strBuffer) {
    // Create a char * span across destBuffer which can be used to copy strings to
    // the strBuffer. charArrayShape[0] is the number of strings, charArrayShape[1]
    // is the fixed string length (which allows for a trailing null byte).
    const gsl::span<char *> stringSpan(
        reinterpret_cast<char **>(destBuffer.data()), charArrayShape[0]);
    for (std::size_t i = 0; i < stringSpan.size(); ++i) {
        const int strLen = strlen(stringSpan[i]);
        const int offset = i * charArrayShape[1];
        for (int j = 0; j < strLen; ++j) {
            strBuffer[offset + j] = stringSpan[i][j];
        }
        strBuffer[offset + strLen] = '\0';
    }
}

//------------------------------------------------------------------------------------
void allocateStringMemForDestBuffer(std::vector<std::string> & strValues,
                                    const std::vector<int> & charArrayShape,
                                    std::vector<char> & destBuffer) {
    // Allocate memory to hold the string values and point the destBuffer
    // contents to that memory. Use a string vector (from caller) to get the
    // nice memory management (ie, to prevent leaks). Use the charArrayShape
    // values to allocate enough memory so the unpackStringsFromCharArray
    // can simply do strcpy's to transfer the data.
    const std::string fillString(charArrayShape[1], '\0');
    strValues.assign(charArrayShape[0], fillString);

    // Use a char * span to facilitate the assignment of the string vector's allocated
    // memory to the char * pointers in destBuffer.
    const gsl::span<char *> stringSpan(
        reinterpret_cast<char **>(destBuffer.data()), charArrayShape[0]);
    for (int i = 0; i < charArrayShape[0]; ++i) {
        stringSpan[i] = strValues[i].data();
    }
}

//------------------------------------------------------------------------------------
void unpackStringsFromCharArray(const std::vector<char> & strBuffer,
                                const std::vector<int> & charArrayShape,
                                std::vector<char> & destBuffer) {
    // destBuffer is assumed to be setup with char * pointers that point to memory
    // allocated with enough size to hold the values in strBuffer. That leaves it up
    // to this function to just do strcpy's to transfer the data. Use a char * span
    // to facilitate the transfer of the string values.
    const gsl::span<char *> stringSpan(
        reinterpret_cast<char **>(destBuffer.data()), charArrayShape[0]);
    for (int i = 0; i < charArrayShape[0]; ++i) {
        const int offset = i * charArrayShape[1];
        const auto strEnd = std::find(strBuffer.begin() + offset, strBuffer.end(), '\0');
        if (strEnd == strBuffer.end()) {
            throw eckit::Exception("End of string not found during MPI transfer", Here());
        }
        strncpy(stringSpan[i], strBuffer.data() + offset, charArrayShape[1]);
    }
}

//------------------------------------------------------------------------------------
void readerSaveDestVarGlobal(const ReaderPoolBase & ioPool,
                             const std::string & varName,
                             const std::vector<char> & srcBuffer,
                             const ioda::Dimensions_t & destNlocs,
                             const bool doLocSelection,
                             const int & varNumber,
                             std::vector<char> & destBuffer,
                             ioda::Variable & destVar) {
    // Note that for variables not dimensioned by Location, varShape will be
    // the same for source (file) and destination (obs space) groups. For the
    // variables dimensioned by Location, varShape will serve as a template
    // shape of which the code will need to replace the Location (first) dimension
    // with the proper size before using.
    const ioda::Dimensions_t varDataTypeSize = getVarDataTypeSize(destVar, varName);
    const std::vector<ioda::Dimensions_t> varShape = destVar.getDimensions().dimsCur;
    const bool varIsStringVector = destVar.isA<std::string>();

    // Avoid unnecessary work when the destination variable in the non-pool task is empty.
    // In this case, the creation of the variable has already put the variable in the desired
    // state (ie, zero size). Note that doing this also supports the zero obs case.
    //
    // When the variable is a string vector, the vector entries are char * pointers to
    // allocated memory holding the string values. Need to convert the string vector to
    // a char array, transfer the char array, then convert back to a string vector.
    if (ioPool.commPool() != nullptr) {
        // Transfer the variable data to the assigned ranks' obs spaces
        for (const auto & distMap : ioPool.distributionMap()) {
            // skip over the entry for this rank
            if (static_cast<size_t>(distMap.first) == ioPool.commAll().rank()) {
                continue;
            }
            ioda::Dimensions_t destVarSize;
            ioPool.commAll().receive(&destVarSize, 1, distMap.first, msgIsVariableSize);
            if (destVarSize > 0) {
                // select variable values into the destBuffer according to the distMap.
                const int numBytes = varDataTypeSize *
                    calcAdjustedNumElements(varShape, distMap.second.size(), doLocSelection);
                readerTransferBuffers(srcBuffer, distMap.second, varDataTypeSize,
                                      varShape, numBytes, doLocSelection, destBuffer);

                // Send the data to the destination rank
                if (varIsStringVector) {
                    // charArrayShape is a two element vector, first element is the number
                    // of strings, the second is the maximum string length plus one to hold
                    // a terminating null byte (which makes it easier to unpack).
                    std::vector<int> charArrayShape(2, 0);
                    charArrayShape[0] = numBytes / sizeof(char *);
                    charArrayShape[1] =
                        findMaxStringLength(destBuffer, charArrayShape[0]) + 1;
                    ioPool.commAll().send(charArrayShape.data(), 2,
                                          distMap.first, msgIsVariableSize);

                    // Allocate a string buffer (vector of char) that has enough space
                    // to hold the strings pointed to by the char * pointers in
                    // destBuffer. Then copy the strings into the string buffer.
                    std::vector<char> strBuffer(charArrayShape[0] * charArrayShape[1], '\0');
                    packStringsIntoCharArray(destBuffer, charArrayShape, strBuffer);
                    ioPool.commAll().send(strBuffer.data(), strBuffer.size(),
                                          distMap.first, varNumber);
                } else {
                    ioPool.commAll().send(destBuffer.data(), numBytes,
                                          distMap.first, varNumber);
                }
            }
        }
    } else {
        ioda::Dimensions_t destVarSize = destVar.getDimensions().numElements;
        ioPool.commAll().send(&destVarSize, 1, ioPool.rankAssignment()[0].first,
                              msgIsVariableSize);
        if (destVarSize > 0) {
            // Receive the data from the pool member rank
            const int numBytes = varDataTypeSize *
                calcAdjustedNumElements(varShape, destNlocs, doLocSelection);
            // Used for transferring string variable values.
            std::vector<std::string> strValues;
            if (varIsStringVector) {
                // Get the character array shape from the sender
                std::vector<int> charArrayShape(2, 0);
                ioPool.commAll().receive(charArrayShape.data(), 2,
                                         ioPool.rankAssignment()[0].first, msgIsVariableSize);

                // Allocate a string buffer (vector of char) that has enough space
                // to hold the strings pointed to by the char * pointers in
                // destBuffer. Then copy the strings into the string buffer.
                std::vector<char> strBuffer(charArrayShape[0] * charArrayShape[1], '\0');
                ioPool.commAll().receive(strBuffer.data(), strBuffer.size(),
                                         ioPool.rankAssignment()[0].first, varNumber);

                // Allocate memory to hold the string values and point the destBuffer
                // contents to that memory. Use a string vector to get the
                // nice memory management (ie, to prevent leaks).
                allocateStringMemForDestBuffer(strValues, charArrayShape, destBuffer);
                unpackStringsFromCharArray(strBuffer, charArrayShape, destBuffer);
            } else {
                ioPool.commAll().receive(destBuffer.data(), numBytes,
                                         ioPool.rankAssignment()[0].first, varNumber);
            }

            // Write values into memGroup (obs space)
            readerSaveDestVar(varName, destBuffer, destVar);
        }
    }
}

//------------------------------------------------------------------------------------
void readerTransferVarData(const ReaderPoolBase & ioPool,
                           const ioda::Group & fileGroup, ioda::Group & memGroup,
                           std::string & groupStructureYaml) {
    // Deserialize the yaml string into an eckit YAML configuration object which
    // can be used to figure out whether each variable is dimensioned by Location.
    const eckit::YAMLConfiguration config(groupStructureYaml);

    // Allocate a buffer (vector of char) for reading data from the file (srcBuffer).
    // This buffer needs to be large enough to hold any of the variables in the file
    // so calculate the maximum number of elements in any variable and multiply that
    // by the maximum data type size to get the number of bytes large enough to hold any
    // of the file's variables. Note that only tasks in the io pool need a srcBuffer,
    // so set the size of srcBuffer to zero on the non-pool members.
    //
    // Do the same for a destination buffer, destBuffer.
    //
    // Note that sourceMaxElements is based on the number of Locations in the file,
    // whereas destMaxElements is based on the number of Locations for the obs space
    // on each task.
    std::size_t srcNlocs;
    if (ioPool.commPool() != nullptr) {
        // On a pool member, get the number of locations from the associated input file
        srcNlocs = fileGroup.vars.open("Location").getDimensions().dimsCur[0];
    } else {
        // On a non-pool member, set the srcNlocs to zero (note that srcBuffer is not
        // used on the non-pool members.
        srcNlocs = 0;
    }
    const std::size_t destNlocs = memGroup.vars.open("Location").getDimensions().dimsCur[0];

    const ioda::Dimensions_t sourceMaxElements =
        calcSourceMaxElements(ioPool, srcNlocs, config);
    const ioda::Dimensions_t destMaxElements = calcDestMaxElements(ioPool, config);
    const ioda::Dimensions_t maxDataTypeSize = getMaxDataTypeSize();
    std::vector<char>srcBuffer(sourceMaxElements * maxDataTypeSize);
    std::vector<char>destBuffer(destMaxElements * maxDataTypeSize);

    // Set up a variable number that will be used for the tag value for the
    // MPI send/recv calls. Need to start numbering at a specified value.
    // See comments above where mpiVariableNumberStart is set.
    int varNumber = mpiVariableNumberStart;

    // Walk through the dimensions section of the configuration and transfer the
    // data from pool member to itself and its assigned ranks.
    std::vector<eckit::LocalConfiguration> dimConfigs;
    config.get("dimensions", dimConfigs);
    for (std::size_t i = 0; i < dimConfigs.size(); ++i) {
        const std::string dimName = dimConfigs[i].getString("dimension.name");
        ioda::Variable destVar = memGroup.vars.open(dimName);

        // Determine if we need to do location selection on this variable.
        const bool doLocSelection = setDoLocSelection(dimName, dimName);

        // On pool members only, read in from the source into the source buffer
        // and save in the local obs space.
        if (ioPool.commPool() != nullptr) {
            // Avoid unnecessary work when the destination variable is empty. In this case,
            // the creation of the variable has already put the variable in the desired
            // state (ie, zero size). Note that doing this also supports the zero obs case.
            if (destVar.getDimensions().numElements > 0) {
                // Read variable from the source (input file), and replace fill with
                // the corresponding JEDI missing value.
                Variable srcVar = fileGroup.vars.open(dimName);
                readerLoadSourceVarReplaceFill(ioPool, srcVar, dimName, srcBuffer);

                // Transfer the variable data to this rank's obs space
                const std::vector<std::size_t> & myLocIndices =
                    ioPool.distributionMap().at(ioPool.commAll().rank());
                readerSaveDestVarLocal(dimName, srcBuffer, myLocIndices, destNlocs,
                                       doLocSelection, destBuffer, destVar);
            }
        }

        // Transfer data from the pool members to their assigned non pool member ranks.
        readerSaveDestVarGlobal(ioPool, dimName, srcBuffer, destNlocs, doLocSelection,
                                varNumber, destBuffer, destVar);
        varNumber += 1;
    }

    // Walk through the variables section of the configuration and transfer the data
    // from pool member to itself and its assigned ranks.
    std::vector<eckit::LocalConfiguration> varConfigs;
    config.get("variables", varConfigs);
    for (std::size_t i = 0; i < varConfigs.size(); ++i) {
        const std::string varName = varConfigs[i].getString("variable.name");
        const std::vector<std::string> varDimNames =
            varConfigs[i].getStringVector("variable.dimensions");

        // All ranks will need to open the destination (memGroup) variable. We can
        // get useful info from this variable.
        //
        // Note that for variables not dimensioned by Location, varShape will be
        // the same for source (file) and destination (obs space) groups. For the
        // variables dimensioned by Location, varShape will serve as a template
        // shape of which the code will need to replace the Location (first) dimension
        // with the proper size before using.
        ioda::Variable destVar = memGroup.vars.open(varName);

        // Determine if we need to do location selection on this variable.
        const bool doLocSelection = setDoLocSelection(varName, varDimNames[0]);

        // On pool members only, read in from the source into the source buffer
        // and save in the local obs space.
        if (ioPool.commPool() != nullptr) {
            // Read variable from the source (input file), and replace fill with
            // the corresponding JEDI missing value.
            Variable srcVar = fileGroup.vars.open(varName);
            readerLoadSourceVarReplaceFill(ioPool, srcVar, varName, srcBuffer);

            // Transfer the variable data to this rank's obs space
            const std::vector<std::size_t> & myLocIndices =
                ioPool.distributionMap().at(ioPool.commAll().rank());
            readerSaveDestVarLocal(varName, srcBuffer, myLocIndices, destNlocs,
                                   doLocSelection, destBuffer, destVar);
        }

        // Transfer data from the pool members to their assigned non pool member ranks.
        readerSaveDestVarGlobal(ioPool, varName, srcBuffer, destNlocs, doLocSelection,
                                varNumber, destBuffer, destVar);
        varNumber += 1;
    }
}

}  // namespace IoPool
}  // namespace ioda
