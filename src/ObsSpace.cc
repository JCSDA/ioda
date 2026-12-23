/*
 * (C) Copyright 2017-2021 UCAR
 * (C) Crown copyright 2026, Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#include "ioda/ObsSpace.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <gsl/gsl-lite.hpp>

#include "core/IodaUtils.h"
#include "eckit/config/Configuration.h"
#include "eckit/exception/Exceptions.h"
#include "ioda/Copying.h"
#include "ioda/Engines/EngineUtils.h"
#include "ioda/Misc/StringFuncs.h"
#include "ioda/ObsGroup.h"
#include "ioda/ObsSpaceParameters.h"
#include "ioda/Variables/VarUtils.h"
#include "ioda/Variables/Variable.h"
#include "ioda/containers/ColumnMetadata.h"
#include "ioda/containers/Constants.h"
#include "ioda/containers/CreateIFrame.h"
#include "ioda/containers/FrameMetadata.h"
#include "ioda/containers/FrameUtils.h"
#include "ioda/containers/IFrame.h"
#include "ioda/core/OsdfSchemaCheck.h"
#include "ioda/distribution/Accumulator.h"
#include "ioda/distribution/Distribution.h"
#include "ioda/distribution/DistributionFactory.h"
#include "ioda/distribution/DistributionUtils.h"
#include "ioda/distribution/PairOfDistributions.h"
#include "ioda/ioPool/IoPoolParameters.h"
#include "ioda/ioPool/ReaderPoolBase.h"
#include "ioda/ioPool/ReaderPoolFactory.h"
#include "ioda/ioPool/WriterPoolBase.h"
#include "ioda/ioPool/WriterPoolFactory.h"
#include "ioda/reader/ObsReader.hpp"
#include "ioda/reader/distribute/distributeObs.hpp"
#include "ioda/writer/ObsWriter.hpp"
#include "oops/mpi/mpi.h"
#include "oops/util/DateTime.h"
#include "oops/util/Duration.h"
#include "oops/util/Logger.h"
#include "oops/util/Timer.h"
#include "oops/util/abor1_cpp.h"
#include "oops/util/missingValues.h"

namespace ioda {
namespace {

//--------------------------------------------------------------------------
/// \brief place name and numerical suffix list into a canonical form
/// \param name input name
/// \param suffixList input suffix (numerical) list
/// \param canonicalName canonical form of the name
/// \param canonicalSuffixList canonical form of the suffix list
void genCanonicalNameAndSuffixList(const std::string & name,
                                   const std::vector<int> & suffixList,
                                   std::string & canonicalName,
                                   std::vector<int> & canonicalSuffixList) {
    // There are four combinations of name and suffixList to consider
    //           name               suffixList
    //     1.   var (no _n suffix)    [ ]  (empty)
    //     2.   var                   [ i, j, k ] (not empty)
    //     3.   var_n (with suffix)   [ ]
    //     4.   var_n                 [ i, j, k ]
    //
    // Note that 4 is an ambiguous specification. Issue a warning so we
    // can track down any usage of this.

    // The canonical form is:
    //       name         suffixList
    //   1.   var            [ ]
    //   2.   var            [ i, j, k ]
    //   3.   var            [ n ]
    //   4.   var            [ n ]

    // Check to see if the variable has a numerical suffix (_n). Note that
    // extractChannelSuffixIfPresent will not set nameWithoutNumSuffix and
    // suffixNum if the suffix is not present. However, these variables
    // are only used when the variable does have a numerical suffix (in which
    // case these variables will be set properly).
    int suffixNum = -1;
    std::string nameWithoutNumSuffix("");
    const bool nameHasNumericalSuffix = extractChannelSuffixIfPresent(
                                            name, nameWithoutNumSuffix, suffixNum);

    // Issue a warning for the ambiguous spec where the input argument name has
    // a numerical suffix and the input argument suffixList is not empty.
    if (nameHasNumericalSuffix && (!suffixList.empty())) {
    // Ambiguous case where both variable numerical suffix and suffixList are specified.
    // The numerical suffix will be used and the suffixList will be ignored.
        oops::Log::info()
            << "WARNING: get_db was called with ambiguous arguments: " << std::endl
            << "    name = " << name << std::endl
            << "    suffixList = " << suffixList << std::endl
            << "    Execution will continue and suffixList will be ignored." << std::endl;
    }

    if (nameHasNumericalSuffix) {
        canonicalName = nameWithoutNumSuffix;
        canonicalSuffixList = { suffixNum };
    } else {
        canonicalName = name;
        canonicalSuffixList = suffixList;
    }
}

/// \brief Fills companion records with the first non-missing value in the corresponding original
/// record.
///
/// (This is a utility function called during obsspace extension; see the comment at the start of
/// ObsSpace::extendObsSpace for the definitions of *companion* and *original* records.)
///
/// \param recidx
///   Maps record indices to vectors of indices of locations belonging to these records.
/// \param companionRecordIndexOffset
///   Offset of companion record indices with respect to the corresponding original record indices.
/// \param originalLocations
///   Variable values at locations belonging to original records.
/// \param[inout] companionLocations
///   Variable values at locations belonging to companion records. On input, assumed to be filled
///   with missing value indicators; on output, filled with the first non-missing value found in the
///   corresponding original record.
template <typename DataType>
void fillCompanionLocations(const ObsSpace::RecIdxMap &recidx,
                            const size_t companionRecordIndexOffset,
                            const gsl::span<const DataType> & originalLocations,
                            const gsl::span<DataType> & companionLocations) {
  const DataType missing = util::missingValue<DataType>();
  const size_t numOriginalLocations = originalLocations.size();

  for (const auto & recordindex : recidx) {
    // Only deal with records in the original ObsSpace.
    if (recordindex.first >= companionRecordIndexOffset) break;

    // Find the first non-missing value in the original record.
    DataType fillValue = missing;
    for (const auto & jloc : recordindex.second) {
      if (originalLocations[jloc] != missing) {
        fillValue = originalLocations[jloc];
        break;
      }
    }

    // Fill the companion record with the first non-missing value in the original record.
    if (fillValue != missing) {
      for (const auto & jloc : recidx.at(recordindex.first + companionRecordIndexOffset)) {
        companionLocations[jloc - numOriginalLocations] = fillValue;
      }
    }
  }
}

}  // namespace

// -----------------------------------------------------------------------------
int ObsSpace::instances_ = 0;
// -----------------------------------------------------------------------------

// ----------------------------- public functions ------------------------------
// -----------------------------------------------------------------------------
/*!
 * \details Config based constructor for an ObsSpace object. This constructor will read
 *          in from the obs file and transfer the variables into the obs container. Obs
 *          falling outside the DA timing window, specified by bgn and end, will be
 *          discarded before storing them in the obs container.
 *
 * \param[in] config ECKIT configuration segment holding obs types specs
 * \param[in] comm   MPI communicator containing all processes that hold the observations for a
 *                   given time slot or sub-window.
 * \param[in] bgn    DateTime object holding the start of the DA timing window
 * \param[in] end    DateTime object holding the end of the DA timing window
 * \param[in] time   MPI communicator across time so that the 2D array of processes represented by
 *                   the product of the comm and time communicators hold all observations in the
 *                   ObsSpace.
 */
ObsSpace::ObsSpace(const eckit::Configuration & config, const eckit::mpi::Comm & comm,
                   const util::TimeWindow timeWindow,
                   const eckit::mpi::Comm & timeComm)
                     : timeWindow_(timeWindow), commMPI_(comm), commTime_(timeComm),
                       obs_group_(),
                       obs_params_(std::make_unique<ObsSpaceParameters>(
                           config, timeWindow_, comm, timeComm)),
                       obsvars_(), instance_(++instances_)
{
    // Save some of the more frequently used parameter values, as well as some
    // derived values, into data members for easy access. Also check some settings
    // for the use of the new OSDF container (which for now has limited functionality).
    // The recordCheckParameterInfo function needs to be called first thing since
    // it sets data members that are used in the constructor (eg, obsname_).
    recordCheckParameterInfo();

    // Create a vector of obsdatain configs (one per input file) for the loop below
    std::vector<eckit::LocalConfiguration> obsDataInConfigs =
        expandInputFileConfigs(obs_params_->top_level_.obsDataIn.value());

    // Create the obs data container, and report which one is being used. This is done
    // up front (before the data transfer below) so that the container in use is known
    // while the reader is executing (and issuing subsequent messages).
    if (use_dataframe_) {
        // Using the new OSDF obs container.
        // The standalone function createIFrame will check that
        // we have a valid dataframe type.
        osdf_ = osdf::createIFrame(obs_params_->top_level_.dataFrameType);
    } else {
        // Using current ObsGroup/ObsStore obs container
        obs_group_ = std::make_unique<ObsGroup>();
    }
    oops::Log::info() << obsname() << ": using " << containerName()
                      << " obs data container" << std::endl;

    // Transfer data from the input source (file or generator) into the obs container
    if (use_dataframe_) {
        // Transfer obs from the input files to the OSDF container.
        reader::obsRead(obsDataInConfigs,
                        obs_params_->top_level_.ioPool.value(),
                        obs_params_->top_level_.distribution.value().params.value(), comm,
                        obs_params_->top_level_.simVars.value().variables(),
                        timeWindow_, this->obsname(), dist_, osdf_,
                        obs_src_stats_, osdfMetadata_);

        // Set the sizes of the dimensions
        dim_info_.set_dim_size(ObsDimensionId::Location, obs_src_stats_.nlocs);
        const int numChans = osdfMetadata_.getDimNums("Channel").size();
        if (numChans > 0) {
            dim_info_.set_dim_size(ObsDimensionId::Channel, numChans);
        }
    } else {
        // Create an MPI distribution object
        const auto & distParams = obs_params_->top_level_.distribution.value().params.value();
        dist_ = DistributionFactory::create(obs_params_->comm(), distParams);

        // Load the obs space data (into obs_group_) from the obs source (file or generator)
        ObsGroup tempObsGroup;
        ObsSourceStats obsSourceStats;
        bool hasObservations = false;
        for (size_t i = 0; i < obsDataInConfigs.size(); ++i) {
            load(obsDataInConfigs[i], tempObsGroup, obsSourceStats);
            if (obsSourceStats.gNlocs > 0) {
              hasObservations = true;
              appendObsGroup(tempObsGroup, obsSourceStats);
            }
        }
        if (!hasObservations) {
            appendObsGroup(tempObsGroup, obsSourceStats);
        }
    }

    // The distribution object has a notion of patch obs which are the observations
    // "owned" by the corresponding obs space. When an overlapping distribution (eg, Halo)
    // is used, there is a need to identify all the unique obs (ie, locations) for functions
    // that access obs across the MPI tasks. Computing an ObsVector dot product, and
    // output IO are two examples. The ownership (patch) marks which obs participate in
    // the MPI distributed functions, and collectively make up a total set of obs that contain
    // no duplicates.
    //
    // Take the Halo distribution for an example. Each MPI task holds locations (obs) that
    // are within a horizontal radius from a given center point. This brings up the situation
    // where multiple obs spaces (geographic neighbors) can both contain the same locations
    // since their spatial coverages can overlap. The ownership is given to the MPI task whose
    // center is closer to that location. That way one MPI task owns the obs and the other
    // does not which is then used to make sure the duplicate location is not used in
    // MPI collective operations (such as the dot product function).
    dist_->computePatchLocs();

    // Assign Location variable with the source index numbers that were kept
    assignLocationValues();

    // Construct the data member lists for obsvars_, initial_obsvars_, derived_obsvars_
    // and assimvars_.
    categorizeObsVariables();

    // Construct the recidx_ map
    buildRecIdx();

    fillChanNumToIndexMap();

    if (obs_params_->top_level_.obsExtend.value() != boost::none) {
        extendObsSpace(*(obs_params_->top_level_.obsExtend.value()));
    }

    createMissingObsErrors();

    // Columns created above, after the reader distributed the obs, must have been created on
    // every MPI task.
    checkSchemaConsistency("ObsSpace constructor");

    oops::Log::debug() << obsname() << ": " << globalNumLocsOutsideTimeWindow()
    << " observations are outside of time window out of " << sourceNumLocs() << std::endl;
    oops::Log::debug() << obsname() << ": " << globalNumLocsRejectQC()
    << " observations were rejected by QC checks out of " << sourceNumLocs() << std::endl;

    // Determine seed for random number generator that is reproducible when re-running
    // but does not repeat itself over analysis cycles, ensemble members or obs type
    util::DateTime ref(1623, 6, 19, 0, 0, 0);
    ASSERT(timeWindow_.start() > ref);
    util::Duration dt(timeWindow_.start() - ref);
    seed_ = dt.toSeconds();

    // Won't repeat if more seconds between analysis cycles than members in EDA
    seed_ += config.getInt("obs perturbations seed", 0);

    //           31622400 seconds max in 1 year
    //        12197962800 seed at this step for 2010-01-01T03:00:00Z
    seed_ += 100000000000 * instance_;

    oops::Log::trace() << "ObsSpace::ObsSpace constructed name = " << obsname() << std::endl;
}

// -----------------------------------------------------------------------------
ObsSpace::~ObsSpace() = default;

// -----------------------------------------------------------------------------
const ObsSpaceParameters & ObsSpace::params() const {
    return *obs_params_;
}

// -----------------------------------------------------------------------------
void ObsSpace::save(bool preserveDistribution) {
    // Catch any divergence in the column schema introduced during the run, even when no output
    // file is written.
    checkSchemaConsistency("ObsSpace::save");

    // Determine if we should continue on to write out a file. Conditions for
    // writing out a file are:
    //     1. The obsdataout parameter is specified in the YAML configuration
    //     2. The emptyOspaceAction is set to create output (create_empty_output_file_ == true)
    //         OR
    //        there are more than zero observations across all MPI ranks.

    if (obs_params_->top_level_.obsDataOut.value() != boost::none) {
      if (create_empty_output_file_ || obs_src_stats_.gNlocs > 0) {
        if (use_dataframe_) {
          writer::obsWrite(*(obs_params_->top_level_.obsDataOut.value()),
                           obs_params_->top_level_.ioPool,
                           obs_params_->comm(), obs_params_->timeComm(),
                           this->obsname(), dist_, osdf_,
                           osdfMetadata_, this->obs_group_vars(), preserveDistribution);
        } else {
          std::vector<bool> patchObsVec(nlocs());
          dist_->patchObs(patchObsVec);

          IoPool::WriterPoolCreationParameters createParams(
              obs_params_->comm(), obs_params_->timeComm() ,
              obs_params_->top_level_.obsDataOut.value()->engine.value().engineParameters,
              patchObsVec, obs_params_->top_level_.obsDataOut.value()->writeMultipleFiles);
          std::unique_ptr<IoPool::WriterPoolBase> writePool =
              IoPool::WriterPoolFactory::create(obs_params_->top_level_.ioPool, createParams);

          writePool->initialize();
          writePool->save(*obs_group_);
          // Wait for all processes to finish the save call so that we know the file
          // is complete and closed.
          oops::Log::info() << obsname() << ": save database to " << *writePool << std::endl;
          this->comm().barrier();
          writePool->finalize();

          // Call the mpi barrier command here to force all processes to wait until
          // all processes have finished writing their files. This is done to prevent
          // the early processes continuing and potentially executing their obs space
          // destructor before others finish writing. This situation is known to have
          // issues with hdf file handles getting deallocated before some of the MPI
          // processes are finished with them.
          this->comm().barrier();
        }
      } else {
        oops::Log::info() << obsname() << " : skipping output due to an empty obs space "
                                       << "with the skip output action enabled" << std::endl;
      }
    } else {
        oops::Log::info() << obsname() << " : no output" << std::endl;
    }
}

// -----------------------------------------------------------------------------
std::size_t ObsSpace::nvars() const {
    // Nvars is the number of variables in the ObsValue group. By querying
    // the ObsValue group, nvars will keep track of new variables that are added
    // during a run.
    // Some of the generators, upon construction, do not create variables in ObsValue
    // since the MakeObs function will do that. In this case, they instead create
    // error estimates in ObsError with the expectation that ObsValue will be filled
    // in later. So upon construction, nvars will be the number of variables in ObsError
    // instead of ObsValue.
    // Because of the generator case above, query ObsValue first and if ObsValue doesn't
    // exist query ObsError.
    std::size_t numVars = 0;
    if (use_dataframe_) {
        numVars = osdfMetadata_.getNumVars();
    } else {
        if (obs_group_->exists("ObsValue")) {
             numVars = obs_group_->open("ObsValue").vars.list().size();
        } else if (obs_group_->exists("ObsError")) {
             numVars = obs_group_->open("ObsError").vars.list().size();
        }
    }
    return numVars;
}

// -----------------------------------------------------------------------------
const std::vector<std::string> & ObsSpace::obs_group_vars() const {
    return obs_params_->top_level_.obsDataIn.value().obsGrouping.value().obsGroupVars;
}

// -----------------------------------------------------------------------------
std::string ObsSpace::obs_sort_var() const {
    return obs_params_->top_level_.obsDataIn.value().obsGrouping.value().obsSortVar;
}

// -----------------------------------------------------------------------------
std::string ObsSpace::obs_sort_group() const {
    return obs_params_->top_level_.obsDataIn.value().obsGrouping.value().obsSortGroup;
}

// -----------------------------------------------------------------------------
std::string ObsSpace::obs_sort_order() const {
    return obs_params_->top_level_.obsDataIn.value().obsGrouping.value().obsSortOrder;
}

// -----------------------------------------------------------------------------
std::string ObsSpace::distname() const {
    return dist_->name();
}

// -----------------------------------------------------------------------------
/*!
 * \details This method checks for the existence of the group, name combination
 *          in the obs container. If the combination exists, "true" is returned,
 *          otherwise "false" is returned. Also returns true if the ObsSpace is empty.
 *          Backward compatible with names with channel suffixes.
 */
bool ObsSpace::has(const std::string & group, const std::string & name, bool skipDerived) const {
    bool returnVal = false;
    // For an empty obs space, make it appear that any variable exists.
    if (this->empty()) {
        returnVal = true;
    } else {
        if (use_dataframe_) {
            // OSDF container
            // osdfColumnsFor maps the variable onto the column(s) that hold it, so a
            // variable with a second (non-Location) dimension is found under its base name
            // even though it is stored as one column per slice. See osdfColumnsFor for the
            // resolution rule, which is shared with dtype() and groupToUse().
            returnVal = !osdfColumnsFor(group, name).empty() ||
                (!skipDerived && !osdfColumnsFor("Derived" + group, name).empty());
        } else {  // ObsGroup
            // For backward compatibility, recognize and handle appropriately variable names with
            // channel suffixes.
            std::string nameToUse;
            std::vector<int> sliceSelectToUse;
            splitSliceSuffix(group, name, { }, nameToUse, sliceSelectToUse, skipDerived);
            returnVal = strictHas(group, nameToUse, skipDerived);
        }
    }
    return returnVal;
}

// -----------------------------------------------------------------------------
bool ObsSpace::has(const std::string & group) const {
    bool hasgrp = false;
    if (this->empty()) {
        hasgrp = true;
    } else {
        std::vector<std::string> grps = this->listGroups();
        hasgrp = std::find(grps.begin(), grps.end(), group) != grps.end();
    }
    return hasgrp;
}

// -----------------------------------------------------------------------------
/*!
 * \details This method resolves an ObsSpace variable onto the OSDF column(s) that
 *          hold it, and is the single existence/naming rule that has(), dtype() and
 *          groupToUse() are all built on. See osdfVarColumnNames / osdfVarColumns in
 *          IodaUtils for the rule itself, which is shared with OsdfFrameFacade.
 */
std::vector<std::string> ObsSpace::osdfColumnsFor(const std::string & group,
                                                  const std::string & name) const {
    return osdfVarColumns(*osdf_, osdfMetadata_, fullVarName(group, name));
}

// -----------------------------------------------------------------------------
ObsDtype ObsSpace::dtype(const std::string & group, const std::string & name,
                         bool skipDerived) const {
    // Set the type to None if there is no type from the backend
    ObsDtype VarType = ObsDtype::None;

    // Want to make an empty obs space look like any variable exists. Use the special
    // data type marker of "Empty" to distinguish from "None" which is the marker for
    // when the backend doesn't know what type the variable is.
    if (this->empty()) {
        VarType = ObsDtype::Empty;
    } else {
        if (use_dataframe_) {
            // Prefer a "Derived" version of the group, then resolve the variable onto the
            // OSDF column(s) holding it. Going through osdfColumnsFor means the existence
            // decision made here is the same one has() makes, by construction.
            std::string groupToUse = this->groupToUse(group, name, skipDerived);
            std::vector<std::string> columnNames = osdfColumnsFor(groupToUse, name);
            if (columnNames.empty()) {
                // The variable is not in the container under the name as given. If the name
                // carries a numeric suffix, the suffix may be spurious on a variable
                // dimensioned only by Location (stored under the base name). Strip it and
                // re-resolve the group/name, mirroring loadVar and the ObsGroup backend.
                std::string baseName;
                int nameSliceIndex;
                if (extractChannelSuffixIfPresent(name, baseName, nameSliceIndex)) {
                    groupToUse = this->groupToUse(group, baseName, skipDerived);
                    columnNames = osdfColumnsFor(groupToUse, baseName);
                }
            }
            if (!columnNames.empty()) {
                // If the variable exists, get its type from the backend. If the variable doesn't
                // exist, leave the type as "None". Every slice column of a variable shares one
                // type and one units string, so a representative column answers for them all.
                const std::string & columnName = columnNames.front();
                switch (osdf_->getColumnType(columnName)) {
                    case osdf::consts::eDataTypes::eInt:
                        VarType = ObsDtype::Integer;
                        break;
                    case osdf::consts::eDataTypes::eInt64: {
                        // An int64 column can represent a DateTime variable when it carries a
                        // "seconds since <epoch>" units string. So check the units and return
                        // either ObsDtype::DateTime or ObsDtype::Integer_64.
                        const std::string epochUnits = osdf_->getColumnUnits(columnName);
                        const std::string epochPrefix("seconds since ");
                        if (epochUnits.compare(0, epochPrefix.size(), epochPrefix) == 0) {
                            VarType = ObsDtype::DateTime;
                        } else {
                            VarType = ObsDtype::Integer_64;
                        }
                        break;
                    }
                    case osdf::consts::eDataTypes::eFloat:
                        VarType = ObsDtype::Float;
                        break;
                    case osdf::consts::eDataTypes::eString:
                        VarType = ObsDtype::String;
                        break;
                    case osdf::consts::eDataTypes::eChar:
                        VarType = ObsDtype::Bool;
                        break;
                    default:
                        VarType = ObsDtype::None;
                        break;
                }
            }
        } else {
            // For backward compatibility, recognize and handle appropriately variable names with
            // channel suffixes.
            std::string nameToUse;
            std::vector<int> sliceSelectToUse;
            splitSliceSuffix(group, name, { }, nameToUse, sliceSelectToUse, skipDerived);

            const std::string groupToUse = this->groupToUse(group, nameToUse, skipDerived);

            // TODO(vahl): Remove inefficiency here that "has" call is unnecessary if derived group
            //             was returned by groupToUse above. It's already been verified to exist.
            if (has(groupToUse, nameToUse, skipDerived)) {
                const std::string varNameToUse = fullVarName(groupToUse, nameToUse);
                Variable var = obs_group_->vars.open(varNameToUse);
                VarUtils::switchOnSupportedVariableType(
                    var,
                    [&] (int)   {
                        VarType = ObsDtype::Integer;
                    },
                    [&] (int64_t)   {
                        try {
                            // TODO(srh) Workaround to cover when datetime was stored
                            // as a util::DateTime object (back when the obs data container
                            // was a boost::multiindex container). For now, ioda accepts
                            // int64_t offset times with its epoch datetime representation.
                            const util::DateTime epoch = ioda::getEpochAsDtime(var);
                            VarType = ObsDtype::DateTime;
                        } catch (eckit::Exception&) {
                            VarType = ObsDtype::Integer_64;
                        }
                    },
                    [&] (float) {
                        VarType = ObsDtype::Float;
                    },
                    [&] (std::string) {
                        if ((group == "MetaData") && (nameToUse == "datetime")) {
                            // TODO(srh) Workaround to cover when datetime was stored
                            // as a util::DateTime object (back when the obs data container
                            // was a boost::multiindex container). For now ioda accepts
                            // string datetime representation.
                            VarType = ObsDtype::DateTime;
                        } else {
                            VarType = ObsDtype::String;
                        }
                    },
                    [&] (char) {
                        VarType = ObsDtype::Bool;
                    },
                    VarUtils::ThrowIfVariableIsOfUnsupportedType(varNameToUse));
            }  // has()
        }  // !use_dataframe_
    }  // !empty()
    return VarType;
}

// -----------------------------------------------------------------------------
void ObsSpace::removeGroups(const std::vector<std::string> & groups) {
    const std::set<std::string> groupSet(groups.begin(), groups.end());
    // The original obs provider data are treated as read only
    for (const std::string & readOnlyGroup : {"ObsValue", "ObsError", "PreQC"}) {
        if (groupSet.count(readOnlyGroup) > 0) {
            throw eckit::BadValue("ObsSpace::removeGroups: cannot remove the " +
                                  std::string(readOnlyGroup) + " group", Here());
        }
    }
    // Group of a variable name "<group>/<name>", derived the same way as in listGroups()
    auto groupOf = [](const std::string & varName) {
        const std::size_t pos = varName.find_last_of("/");
        return (pos == std::string::npos) ? std::string() : varName.substr(0, pos);
    };
    if (use_dataframe_) {
        // Removing a column re-indexes every later column, so remove them last to first in a
        // single pass to keep the cost linear in the number of columns.
        const std::vector<std::string> colNames = osdf_->columnNames();
        for (auto colName = colNames.rbegin(); colName != colNames.rend(); ++colName) {
            if (groupSet.count(groupOf(*colName)) > 0) osdf_->removeColumn(*colName);
        }
        // Only variables with a slice dimension are registered in the metadata.
        for (const std::string & varName : osdfMetadata_.getMultiSliceVars()) {
            if (groupSet.count(groupOf(varName)) > 0) osdfMetadata_.removeVarDimNames(varName);
        }
    } else {
        for (const std::string & group : groupSet) {
            if (obs_group_->exists(group)) {
                for (const std::string & varName : obs_group_->open(group).vars.list()) {
                    obs_group_->vars.remove(fullVarName(group, varName));
                }
            }
        }
    }
}

// -----------------------------------------------------------------------------
std::vector<std::string> ObsSpace::listGroups() const {
    std::vector<std::string> groupList;
    if (use_dataframe_) {
        // columnNames() returns all of the hierarchical variable names such
        // as a/b or c/d/e, etc. Need to strip off the final "/<name>" section of
        // of these and store the remaining (unique) names. Use a set to
        // uniquify the list of groups. Don't include the top level group.
        std::vector<std::string> columnNames = osdf_->columnNames();
        std::set<std::string> groupNames;
        for (auto & colName : columnNames) {
            const std::size_t pos = colName.find_last_of("/");
            // Skip over any column names that don't have a "/" in their name
            // since these belong to the top level group, and we want to exclude
            // the top level group from the list of groups.
            if (pos != std::string::npos) {
                groupNames.insert(colName.substr(0, pos));
            }
        }
        groupList.assign(groupNames.begin(), groupNames.end());
    } else {
        groupList = obs_group_->listObjects<ObjectType::Group>(true);
    }
    return groupList;
}

// -----------------------------------------------------------------------------
std::vector<std::string> ObsSpace::listVariables(const bool osdfListColumns) const {
    // For this function, return the full path to the variable.
    // For the variable name itself, use the canonical form of the name
    // (without the numerical suffix) when the variable has channels.
    // Otherwise, use the original name.
    std::vector<std::string> varList;
    if (use_dataframe_) {
        // The osdfListColumns parameter helps with comparing OSDF-based ObsSpace with
        // either another OSDF-based ObsSpace or with an ObsGroup-based ObsSpace.
        // The ObsGroup variables names will match up one-to-one with the OSDF column
        // names except for the following two cases:
        //   1. "Location" variable in the ObsGroup is "sourceLocationIndices" column in the OSDF
        //   2. "Channel" variable in the ObsGroup has no corresponging column in the OSDF since
        //      the channel information is kept in the osdfMetadata_ object instead of a column
        //      in the OSDF.
        //
        // When osdfListColumns is true, we simply list all column names.
        // When osdfListColumns is false, we want to make the list of variable names look like the
        // ObsGroup variable names so we apply the following workarounds:
        //   1. TODO(srh) Currently, the OSDF keeps location indices in "sourceLocationIndices"
        //      which causes a mismatch with the ObsGroup case where these data are stored
        //      in a variable names "Location". We want these lists to look alike between
        //      the ObsGroup and OSDF so change "sourceLocationIndices" to "Location"
        //      as a workaround. In the long term, we may want to make the name change
        //      to "Location" in the OSDF container itself.
        //   2. TODO(srh) The channel information for the OSDF is kept in the osdfMetadata_
        //      object instead of a column in the OSDF. For now, we want the variable name
        //      Channel to be listed when there are channels in use in the OSDF. We
        //      will have to decide for the long term if this is good, or if another
        //      design is needed.
        const std::vector<std::string> columnNames = osdf_->columnNames();
        std::set<std::string> variableNamesToList;
        if (!osdfListColumns && osdfMetadata_.getDimNums("Channel").size() > 0) {
            variableNamesToList.insert("Channel");
        }
        for (const auto & colName : columnNames) {
            if (!osdfListColumns && colName == "sourceLocationIndices") {
                variableNamesToList.insert("Location");
                continue;
            }
            // Get the canonical name
            std::string canonicalName;
            std::vector<int> canonicalSuffixList;
            genCanonicalNameAndSuffixList(colName, { }, canonicalName, canonicalSuffixList);
            if (!osdfMetadata_.varSliceDimName(canonicalName).empty()) {
                variableNamesToList.insert(canonicalName);
            } else {
                variableNamesToList.insert(colName);
            }
        }
        varList.assign(variableNamesToList.begin(), variableNamesToList.end());
    } else {
        varList = obs_group_->listObjects<ObjectType::Variable>(true);
    }
    return varList;
}

// -----------------------------------------------------------------------------
// TODO(srh) For now we will make it look like any variable exists when we have
// read in an empty input file. The empty input file can minimally contain only
// the dimension Location set to zero. This is done so that r2d2 can use the exact
// same empty file for any obs type. If we didn't fake the existence of any variable
// then r2d2 would have to supply an empty input file tailored to each obs type which
// contains all of the MetaData variables expected for a particular obs type.
//
// To accomplish making it look like any variables exists, we will have get_db simply
// return immediately with an zero length vector without actually accessing the
// obs_group_ container.
//
// In the future, we may want r2d2 to supply obs type specific empty files. If and when
// that happens, we can remove this "fake-it" method.
void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<int> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(int)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        loadVar<int>(group, name, sliceSelect, vdata, skipDerived);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<int64_t> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(int64)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        loadVar<int64_t>(group, name, sliceSelect, vdata, skipDerived);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<float> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(float)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        loadVar<float>(group, name, sliceSelect, vdata, skipDerived);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<double> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(double)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        // load the float values from the database and convert to double
        std::vector<float> floatData;
        loadVar<float>(group, name, sliceSelect, floatData, skipDerived);
        ConvertVarType<float, double>(floatData, vdata);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<std::string> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(string)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        loadVar<std::string>(group, name, sliceSelect, vdata, skipDerived);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                     std::vector<util::DateTime> & vdata,
                     const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(DateTime)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        std::vector<int64_t> timeOffsets;
        util::DateTime epochDt;
        loadVar<int64_t>(group, name, sliceSelect, timeOffsets, skipDerived);
        if (use_dataframe_) {
            const std::int32_t dateTimeIndex =
                osdf_->getData().getIndex(fullVarName(group, name));
            const std::string epochStr = osdf_->getData().getUnits(dateTimeIndex);
            epochDt = util::DateTime(stripSecondsSincePrefix(epochStr));
        } else {
            Variable dtVar = obs_group_->vars.open(group + std::string("/") + name);
            epochDt = getEpochAsDtime(dtVar);
        }
        vdata = convertEpochDtToDtime(epochDt, timeOffsets);
    }
}

void ObsSpace::get_db(const std::string & group, const std::string & name,
                      std::vector<bool> & vdata,
                      const std::vector<int> & sliceSelect, bool skipDerived) const {
    util::Timer timer(classname(), "get_db(bool)");
    if (this->empty()) {
        vdata.resize(0);
    } else {
        // Boolean variables are currently stored internally as arrays of bytes (with each
        // byte holding one element of the variable).
        // TODO(wsmigaj): Store them as arrays of bits instead, at least in the ObsStore
        // backend, to reduce memory consumption and speed up the get_db and put_db functions.
        std::vector<char> charData(vdata.size());
        loadVar<char>(group, name, sliceSelect, charData, skipDerived);
        vdata.assign(charData.begin(), charData.end());
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::put_db(const std::string & group, const std::string & name,
                     const std::vector<int> & vdata,
                     const std::vector<std::string> & dimList,
                     const std::string& unit) {
    util::Timer timer(classname(), "put_db(int)");
    if (!this->empty()) {
      saveVar(group, name, vdata, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string& group, const std::string& name,
                      const std::vector<int64_t>& vdata,
                      const std::vector<std::string>& dimList,
                      const std::string& unit) {
    util::Timer timer(classname(), "put_db(int64)");
    if (!this->empty()) {
      saveVar(group, name, vdata, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string & group, const std::string & name,
                     const std::vector<float> & vdata,
                     const std::vector<std::string> & dimList,
                     const std::string& unit) {
    util::Timer timer(classname(), "put_db(float)");
    if (!this->empty()) {
      saveVar(group, name, vdata, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string & group, const std::string & name,
                     const std::vector<double> & vdata,
                     const std::vector<std::string> & dimList,
                     const std::string& unit) {
    util::Timer timer(classname(), "put_db(double)");
    if (!this->empty()) {
      // convert to float, then save to the database
      std::vector<float> floatData;
      ConvertVarType<double, float>(vdata, floatData);
      saveVar(group, name, floatData, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string& group, const std::string& name,
                      const std::vector<std::string>& vdata,
                      const std::vector<std::string>& dimList,
                      const std::string& unit) {
    util::Timer timer(classname(), "put_db(string)");
    if (!this->empty()) {
      saveVar(group, name, vdata, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string& group, const std::string& name,
                      const std::vector<util::DateTime>& vdata,
                      const std::vector<std::string>& dimList,
                      const std::string& unit) {
    util::Timer timer(classname(), "put_db(DateTime)");
    if (!this->empty()) {
      // Make sure the variable exists before calling saveVar. Doing it this way instead
      // of through the openCreateVar call in saveVar because of the need to get the
      // epoch value for converting the data before calling saveVar. Use the epoch DateTime
      // parameter for the units if creating a new variable.
      std::vector<int64_t> timeOffsets;
      if (use_dataframe_) {
          const std::int32_t dateTimeIndex = openCreateEpochDtimeColumn(osdf_,
             fullVarName(group, name), obs_params_->top_level_.epochDateTime);
          const std::string epochStr = osdf_->getData().getUnits(dateTimeIndex);
          const util::DateTime epochDtime(stripSecondsSincePrefix(epochStr));
          timeOffsets = convertDtimeToTimeOffsets(epochDtime, vdata);
      } else {
          Variable dtVar;
          openCreateEpochDtimeVar(group, name, obs_src_stats_.gNlocs,
                                  obs_params_->top_level_.epochDateTime,
                                  dtVar, obs_group_->vars);
          const util::DateTime epochDtime = getEpochAsDtime(dtVar);
          timeOffsets = convertDtimeToTimeOffsets(epochDtime, vdata);
      }
      saveVar(group, name, timeOffsets, dimList, unit);
    }
}

void ObsSpace::put_db(const std::string & group, const std::string & name,
                      const std::vector<bool> & vdata,
                      const std::vector<std::string> & dimList,
                      const std::string& unit) {
    util::Timer timer(classname(), "put_db(bool)");
    if (!this->empty()) {
      // Boolean variables are currently stored internally as arrays of bytes (with each byte
      // holding one element of the variable).
      // TODO(wsmigaj): Store them as arrays of bits instead, at least in the ObsStore backend,
      // to reduce memory consumption and speed up the get_db and put_db functions.
      std::vector<char> boolsAsBytes(vdata.begin(), vdata.end());
      saveVar(group, name, boolsAsBytes, dimList, unit);
    }
}

// -----------------------------------------------------------------------------
const ObsSpace::RecIdxIter ObsSpace::recidx_begin() const {
  return recidx_.begin();
}

// -----------------------------------------------------------------------------
const ObsSpace::RecIdxIter ObsSpace::recidx_end() const {
  return recidx_.end();
}

// -----------------------------------------------------------------------------
bool ObsSpace::recidx_has(const std::size_t recNum) const {
  RecIdxIter irec = recidx_.find(recNum);
  return (irec != recidx_.end());
}

// -----------------------------------------------------------------------------
std::size_t ObsSpace::recidx_recnum(const RecIdxIter & irec) const {
  return irec->first;
}

// -----------------------------------------------------------------------------
const std::vector<std::size_t> & ObsSpace::recidx_vector(const RecIdxIter & irec) const {
  return irec->second;
}

// -----------------------------------------------------------------------------
const std::vector<std::size_t> & ObsSpace::recidx_vector(const std::size_t recNum) const {
  RecIdxIter Irec = recidx_.find(recNum);
  if (Irec == recidx_.end()) {
    std::string ErrMsg =
      "ObsSpace::recidx_vector: Record number, " + std::to_string(recNum) +
      ", does not exist in record index map.";
    ABORT(ErrMsg);
  }
  return Irec->second;
}

// -----------------------------------------------------------------------------
std::vector<std::size_t> ObsSpace::recidx_all_recnums() const {
  std::vector<std::size_t> RecNums(obs_src_stats_.nrecs);
  std::size_t recnum = 0;
  for (RecIdxIter Irec = recidx_.begin(); Irec != recidx_.end(); ++Irec) {
    RecNums[recnum] = Irec->first;
    recnum++;
  }
  return RecNums;
}

// -----------------------------------------------------------------------------
void ObsSpace::redistribute(const eckit::Configuration & redistributeConfig) {
  if (!use_dataframe_) {
    std::string errMsg = std::string("ObsSpace::redistribute:") +
      std::string(" Redistribute is only supported for the dataframe backend.");
    throw eckit::NotImplemented(errMsg, Here());
  }
  // Throw an exception if there are any associated data structures, such as ObsVectors,
  // since these will need to be redistributed as well and that is not currently supported.
  if (obs_space_associated_.size() > 0) {
    std::string errMsg = std::string("ObsSpace can only be redistributed when there are no ") +
        std::string("existing ObsVectors or ObsDataVectors attached to it.");
    throw eckit::UnexpectedState(errMsg, Here());
  }

  std::unique_ptr<DistributionParametersBase> distParams =
    DistributionFactory::createParameters(redistributeConfig.getString("name"));
  distParams->deserialize(redistributeConfig);
  // If the new distribution does not want obs grouping applied (currently only possible with
  // the Halo distribution), pass an empty list of group variables so that every location is
  // assigned its own record.
  static const std::vector<std::string> noObsGroupVars;
  const std::vector<std::string> & obsGroupVars =
      distParams->applyObsGrouping() ? this->obs_group_vars() : noObsGroupVars;
  std::vector<std::size_t> recNums;
  ioda::reader::distributeObs(*distParams, this->comm(), obsGroupVars,
                              dist_, osdf_, recNums,
                              obs_params_->top_level_.ioPool.value().maxBatchSize.value());
  // Update the stats that describe the locations on this rank. The others describe the
  // obs source as a whole and do not change.
  ioda::reader::setLocalSourceStats(*osdf_, std::move(recNums), obs_src_stats_);
  // Reset the size of locations
  dim_info_.set_dim_size(ObsDimensionId::Location, obs_src_stats_.nlocs);
  // Recompute patch obs data (for overlapping distributions)
  dist_->computePatchLocs();
  // Assign Location variable with the source index numbers that were kept
  assignLocationValues();
  // Construct the recidx_ map
  buildRecIdx();
}

// -----------------------------------------------------------------------------
void ObsSpace::checkSchemaConsistency(const std::string & context) const {
  if (use_dataframe_) {
    ioda::osdfCheckSchemaAcrossRanks(*osdf_, this->comm(), obsname() + ": " + context);
  }
}

// -----------------------------------------------------------------------------
void ObsSpace::updateObsSpace(const eckit::Configuration & cdaConfig) {
  this->syncAppend();
  // For now, only allow append to run on non-overlapping distributions
  std::string appendDir = cdaConfig.getString("obs append directory");
  if (cdaConfig.has("time window")) {
    util::TimeWindow newWindow(cdaConfig.getSubConfiguration("time window"));
    bool windowShiftedForward = (newWindow.start() > timeWindow_.start());
    timeWindow_ = newWindow;
    obs_params_->updateWindow(cdaConfig);

    // Remove observations that fall outside the new window
    if (windowShiftedForward && this->nlocs() > 0 && this->has("MetaData", "dateTime")) {
      std::vector<util::DateTime> times;
      this->get_db("MetaData", "dateTime", times);
      std::vector<bool> keepLocs = timeWindow_.createTimeMask(times);
      this->reduce(keepLocs);
    }
  }
  if (!(dist_->isNonoverlapping())) {
    std::string errMsg = std::string("ObsSpace::append: Distribution '") + dist_->name() +
                         std::string("' is not yet supported.\n") +
                         std::string("    Must use a non-overlapping distribution for now");
    throw eckit::Exception(errMsg, Here());
  }
    if (obs_params_->top_level_.obsDataIn.value().isFileBackend()) {
        // Grab the file name from the ObsSpace parameters and combine it with the appendDir
        std::string origFileName = obs_params_->top_level_.obsDataIn.value().engine.value().
                                            engineParameters.value().getFileName();
        if (origFileName == "") {
        std::string errMsg =
            std::string("ObsSpace::append: file backend is missing a file name specification");
        throw eckit::Exception(errMsg, Here());
        }
        std::string newFileName = appendDir;
        auto pos = origFileName.find_last_of("/");
        if (pos == std::string::npos) {
        newFileName += "/" + origFileName;
        } else {
        newFileName += "/" + origFileName.substr(pos + 1);
        }
        if (checkFileExists(newFileName)) {
          oops::Log::info() << this->obsname() << ": Appending obs data: " << newFileName
                            << std::endl;
          ObsSourceStats obsSourceStats;
          eckit::LocalConfiguration obsDataInConfig;
          obs_params_->top_level_.obsDataIn.value().serialize(obsDataInConfig);
          obsDataInConfig.set("engine.obsfile", newFileName);

          if (use_dataframe_) {
            // Create temporary osdf to append to
            std::unique_ptr<osdf::IFrame> tempOsdf = osdf::createIFrame(osdf_->frameType());

            // Read the file to be appended into the temporary osdf using a fresh, separate frame
            // metadata object. The reader populates dimension and variable metadata from scratch
            // (e.g. registering the Channel dimension via setDimNums), so it must not be handed
            // the already-populated osdfMetadata_ -- doing so would attempt to re-register
            // dimensions and trip the no-overwrite guard in FrameMetadata::setDimNums. The append
            // below merges the new rows into osdf_; osdfMetadata_ already describes the (unchanged)
            // variable/dimension structure, so this temporary metadata is discarded afterwards.
            osdf::FrameMetadata appendOsdfMetadata;
            reader::obsRead({obsDataInConfig}, obs_params_->top_level_.ioPool.value(),
                            obs_params_->top_level_.distribution.value().params.value(), commMPI_,
                            obs_params_->top_level_.simVars.value().variables(),
                            timeWindow_, this->obsname(), dist_, tempOsdf, obsSourceStats,
                            appendOsdfMetadata);

            // Verify that any multi-slice variable common to both frames uses the same slice
            // dimension before merging. The OSDF append only compares column names/types/units;
            // because a column name encodes the slice-dim index value (foo_3) but not the
            // dimension name, the same variable carried on a different slice dimension
            // with the same index values would produce identical column names and silently merge
            // into a structurally inconsistent result. (Variables present only in the appended
            // frame have no target slice dim and are skipped here -- they are handled by
            // the column reconciliation in osdfAlignColumnsForAppend / the OSDF append.)
            for (const std::string & varName : appendOsdfMetadata.getMultiSliceVars()) {
              const std::string targetDimName = osdfMetadata_.varSliceDimName(varName);
              const std::string appendDimName = appendOsdfMetadata.varSliceDimName(varName);
              if (!targetDimName.empty() && targetDimName != appendDimName) {
                throw eckit::BadValue("ObsSpace::append: variable '" + varName + "' uses second "
                                "dimension '" + appendDimName + "' in the appended file but '" +
                                targetDimName + "' in the existing ObsSpace", Here());
              }
            }

            osdfAlignColumnsForAppend(*osdf_, tempOsdf);
            appendOsdf(tempOsdf, obsSourceStats);
          } else {
            // Load data into a temporary ObsGroup object and append that to the obs_group_
            // data member.
            ObsGroup tempObsGroup;
            load(obsDataInConfig, tempObsGroup, obsSourceStats);
            appendObsGroup(tempObsGroup, obsSourceStats);
          }

          // Rebuild Location values, and ObsSpace data members dist_ (rebuild patch locations)
          // and recidx_
          assignLocationValues();
          dist_->setNumberLocations(this->nlocs());
          dist_->computePatchLocs();
          buildRecIdx();
          appendMissingObsErrors(obsSourceStats.nlocs);
          checkSchemaConsistency("ObsSpace::updateObsSpace");
          for (auto &data : obs_space_associated_) {
            data.get().append();
          }
        } else {
            oops::Log::info() << this->obsname() << ":WARNING no new obs found,"
                                << "Nothing Appended For: "<< newFileName << std::endl;
        }
    } else {
        oops::Log::info() << "WARNING: ObsSpace::append is being used with a generator "
                        << "backend constructed ObsSpace - skipping the append action"
                        << std::endl;
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::reduce(const ioda::CompareAction compareAction, const int threshold,
                      const std::vector<int> & checkValues) {
    ASSERT(checkValues.size() == this->nlocs());
    // Transform the reduce specs into a boolean vector where true means keep,
    // and false means remove.
    std::vector<bool> keepLocs;
    generateLocationsToKeep(compareAction, threshold, checkValues, keepLocs);
    this->reduce(keepLocs);
}

// -----------------------------------------------------------------------------
void ObsSpace::reduce(const std::vector<bool> &keepLocs) {
  if (use_dataframe_) {
    // Remove Locations (rows) from the dataframe and update the ObsSpace info
    osdf_->removeRows(keepLocs);
    dim_info_.set_dim_size(ObsDimensionId::Location, osdf_->numRows());
  } else {
    // Reduce the data values stored in the obs_group_ container
    const std::size_t newNlocs = reduceVarDataValues(keepLocs);

    // Resize the obs_group_ container according to the newNlocs value
    Variable locVar = obs_group_->vars.open("Location");
    obs_group_->resize({std::pair<Variable, Dimensions_t>(locVar, newNlocs)});
    dim_info_.set_dim_size(ObsDimensionId::Location, newNlocs);
  }

  // Update the obs_src_stats_ and recidx_ data members according to the reduce
  // (ie, removed) locations.
  adjustDataMembersAfterReduce(keepLocs);

  // Reduce all the associated data structures
  for (auto & data : obs_space_associated_) {
    data.get().reduce(keepLocs);
  }
}

// -----------------------------------------------------------------------------
void ObsSpace::syncAppend() {
  for (auto &data : obs_space_associated_) {
    data.get().syncAppend();
  }
}

// ----------------------------- private functions -----------------------------
/*!
 * \details This method provides a way to print an ObsSpace object in an output
 *          stream.
 */
void ObsSpace::print(std::ostream & os) const {
  std::size_t totalNlocs = this->globalNumLocs();
  std::size_t nvars = this->obsvariables().size();
  std::size_t nobs = totalNlocs * nvars;

  os << obsname() << ": nlocs: " << totalNlocs
     << ", nvars: " << nvars << ", nobs: " << nobs;
}

// -----------------------------------------------------------------------------
/*!
 * \details This method checks for the existence of the group, name combination
 *          in the obs container. If the combination exists, "true" is returned,
 *          otherwise "false" is returned. Returns false if the ObsSpace is empty.
 *          Searches for name without any alteration for channel suffixes.
 *          Unless skipDerived is true, checks for the existence of both "Derived"
 *          and non-"Derived" groups, and returns true if either group/name is present.
 */
bool ObsSpace::strictHas(const std::string & group, const std::string & name,
                         bool skipDerived) const {
    bool returnVal = false;
    if (use_dataframe_) {
        returnVal = osdf_->hasColumn(fullVarName(group, name)) ||
                (!skipDerived && osdf_->hasColumn(fullVarName("Derived" + group, name)));
    } else {
        returnVal = obs_group_->vars.exists(fullVarName(group, name)) ||
            (!skipDerived && obs_group_->vars.exists(fullVarName("Derived" + group, name)));
    }
    return returnVal;
}

// -----------------------------------------------------------------------------
/*!
 * \details This method checks for the existence of the group in the obs container.
 *          If the group exists, "true" is returned, otherwise "false" is returned.
 *          Returns false if the ObsSpace is empty.
 */
bool ObsSpace::strictHas(const std::string & group) const {
    std::vector<std::string> grps = this->listGroups();
    return std::find(grps.begin(), grps.end(), group) != grps.end();
}

// -----------------------------------------------------------------------------
void ObsSpace::assignLocationValues() {
    if (use_dataframe_) {
        // TODO(srh) function is, for now, only for the ObsGroup container. Location
        // is the dimension variable in the ObsGroup, and the concept of dimensions
        // does not exist in the OSDF dataframe container. For now the source location
        // indices for the OSDF are held in the sourceLocationIndices column. Perhaps
        // we should rename that to "Location" to be consistent with ObsGroup?
    } else {
        // ObsGroup container
        // Only do the assignment if the Location variable exists and if there
        // are more than zero locations.
        if ((obs_src_stats_.locIndices.size() > 0) && (obs_group_->vars.exists("Location"))) {
            // (TODO: srh) the location variable is getting defined as different types
            // by the ioda converters. The converters need to converge on the convention
            // type which is int64_t. But for now, Location can be int64_t, int, float.
            // The static_cast from size_t to int, int64_t and float should be safe, but
            // want to eventually get rid of this and expect only int64_t. The safety of
            // the static_cast exists because the max location index value is limited by
            // the type in the input file (float: 6 or 7 digits of precision,
            // int: ~2 billion, etc) and we are static_cast'ing to the same type as what
            // is in the file.
            Variable locVar = obs_group_->vars.open("Location");
            if (locVar.isA<int>()) {
                std::vector<int> locValues(obs_src_stats_.locIndices.size());
                for (std::size_t i = 0; i < obs_src_stats_.locIndices.size(); ++i) {
                    locValues[i] = static_cast<int>(obs_src_stats_.locIndices[i]);
                }
                locVar.write<int>(locValues);
            } else if (locVar.isA<float>()) {
                std::vector<float> locValues(obs_src_stats_.locIndices.size());
                for (std::size_t i = 0; i < obs_src_stats_.locIndices.size(); ++i) {
                    locValues[i] = static_cast<float>(obs_src_stats_.locIndices[i]);
                }
                locVar.write<float>(locValues);
            } else if (locVar.isA<int64_t>()) {
                std::vector<int64_t> locValues(obs_src_stats_.locIndices.size());
                for (std::size_t i = 0; i < obs_src_stats_.locIndices.size(); ++i) {
                    locValues[i] = static_cast<int64_t>(obs_src_stats_.locIndices[i]);
                }
                locVar.write<int64_t>(locValues);
            } else {
                throw eckit::Exception("Location variable has unexpected data type", Here());
            }
        }
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::load(const eckit::LocalConfiguration & obsDataInConfig,
                    ioda::ObsGroup & destObsGroup, ObsSourceStats & obsSourceStats) {
    util::Timer timer(classname(), "load");
    // Open the source of the data for initializing the destObsGroup
    // Temporarily allow for the new reader to be selected. This is done to allow
    // the new reader to be developed in parallel with the current reader. When the
    // new reader becomes fully functional it will replace the current reader.
    ObsDataInParameters readerParams;
    readerParams.deserialize(obsDataInConfig);
    // If the requested distribution does not want obs grouping applied (currently only
    // possible with the Halo distribution), pass an empty list of group variables to the
    // reader pool so that every location is assigned its own record.
    static const std::vector<std::string> noObsGroupVars;
    const auto & distParams = obs_params_->top_level_.distribution.value().params.value();
    const std::vector<std::string> & obsGroupVars = distParams.applyObsGrouping() ?
        obs_params_->top_level_.obsDataIn.value().obsGrouping.value().obsGroupVars :
        noObsGroupVars;
    IoPool::ReaderPoolCreationParameters createParams(
        obs_params_->comm(), obs_params_->timeComm(),
        readerParams.engine.value().engineParameters, obs_params_->timeWindow(),
        obs_params_->top_level_.simVars.value().variables(), dist_,
        obsGroupVars,
        // DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
        obs_params_->top_level_.obsDataIn.value().prepType);

    std::unique_ptr<IoPool::ReaderPoolBase> readPool =
            IoPool::ReaderPoolFactory::create(obs_params_->top_level_.ioPool, createParams);

    // Make sure the initialize step completes on all tasks before moving on to the
    // load step (with the barrier call). This is especially important for the case
    // where files are being created in the initialize step that are used in the load step.
    readPool->initialize();
    this->comm().barrier();

    // Transfer the obs data from the source to the obs data container (ObsGroup)
    readPool->load(destObsGroup);

    // Record location and record information
    obsSourceStats.nlocs = readPool->nlocs();
    obsSourceStats.nrecs = readPool->nrecs();
    obsSourceStats.locIndices = readPool->index();
    obsSourceStats.recNums = readPool->recnums();

    // After loading the obs data, the obs_src_stats_ global nlocs data are set
    // representing the entire obs source. This is because they are calculated
    // before distributing the data to all of the MPI tasks.
    obsSourceStats.gNlocs = readPool->globalNlocs();
    obsSourceStats.gNlocsOutsideTimewindow = readPool->sourceNlocsOutsideTimeWindow();
    obsSourceStats.gNlocsRejectQc = readPool->sourceNlocsRejectQC();
    obsSourceStats.sourceNlocs = readPool->sourceNlocs();

    // Wait for all processes to finish the load call so that we know the file
    // is complete and closed.
    oops::Log::info() << obsname() << ": read database from " << *readPool << std::endl;
    this->comm().barrier();
    readPool->finalize();
}

// -----------------------------------------------------------------------------
void ObsSpace::appendObsGroup(ObsGroup & appendObsGroup, ObsSourceStats & obsSourceStats) {
  // append the ObsGroup
    obs_group_->append(appendObsGroup);
    updateSourceStatsRecordNumbers(obsSourceStats);

    std::string ChannelName = dim_info_.get_dim_name(ObsDimensionId::Channel);
    if (obs_group_->vars.exists(ChannelName)) {
        std::size_t nChans = obs_group_->vars.open(ChannelName).getDimensions().dimsCur[0];
        dim_info_.set_dim_size(ObsDimensionId::Channel, nChans);
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::appendOsdf(const std::unique_ptr<osdf::IFrame> &appendOsdf,
                          ObsSourceStats &ObsSourceStats) {
    // Number the appended locations after those of the files already read, using the same
    // global offset that updateSourceStatsRecordNumbers applies to the location indices.
    reader::offsetSourceLocationIndices(this->comm(), appendOsdf, obs_src_stats_.sourceNlocs);
    osdf_->append(appendOsdf);
    updateSourceStatsRecordNumbers(ObsSourceStats);
    // (LN) Unlike in the obsGroup case, the osdf append does not allow for appending
    // to an OSDF with fewer columns, so the number of channels does not need updating.
    // If implemented, use osdfMetadata_.getDimNums("Channel").size() > 0
}

// -----------------------------------------------------------------------------

void ObsSpace::updateSourceStatsRecordNumbers(ObsSourceStats &obsSourceStats) {
  // Need to keep obs_src_stats_ indices record numbers unique and the
  // load function will number these starting with zero. Simply add in
  // the offset given by the current values of obs_src_stats_ sourceNlocs
  // and gNrecs (MPI all reduce summation of the local obs_src_stats_ nrecs value)
  // before those get updated.
  std::for_each(obsSourceStats.locIndices.begin(), obsSourceStats.locIndices.end(),
                [&](std::size_t &n) { n += obs_src_stats_.sourceNlocs; });
  std::size_t gNrecs;
  this->comm().allReduce(obs_src_stats_.nrecs, gNrecs, eckit::mpi::Operation::SUM);
  std::for_each(obsSourceStats.recNums.begin(), obsSourceStats.recNums.end(),
                [&](std::size_t &n) { n += gNrecs; });

  // accumulate stats from the obs source
  obs_src_stats_.nrecs += obsSourceStats.nrecs;
  obs_src_stats_.gNlocs += obsSourceStats.gNlocs;
  obs_src_stats_.gNlocsOutsideTimewindow += obsSourceStats.gNlocsOutsideTimewindow;
  obs_src_stats_.gNlocsRejectQc += obsSourceStats.gNlocsRejectQc;
  obs_src_stats_.sourceNlocs += obsSourceStats.sourceNlocs;
  obs_src_stats_.locIndices.insert(obs_src_stats_.locIndices.end(),
                                   obsSourceStats.locIndices.begin(),
                                   obsSourceStats.locIndices.end());
  obs_src_stats_.recNums.insert(obs_src_stats_.recNums.end(), obsSourceStats.recNums.begin(),
                                obsSourceStats.recNums.end());

  // Record locations and channels dimension sizes
  // The HDF library has an issue when a dimension marked UNLIMITED is queried for its
  // size a zero is returned instead of the proper current size. As a workaround for this
  // ask the frame how many locations it kept instead of asking the Location dimension for
  // its size.
  std::size_t nlocs = dim_info_.get_dim_size(ObsDimensionId::Location) + obsSourceStats.nlocs;
  dim_info_.set_dim_size(ObsDimensionId::Location, nlocs);
}

// -----------------------------------------------------------------------------
std::string ObsSpace::containerName() const {
    std::string containerName;
    if (use_dataframe_) {
        containerName = osdf_->frameType();
    } else {
        containerName = std::string("ObsGroup");
    }
    return containerName;
}

// -----------------------------------------------------------------------------
void ObsSpace::recordCheckParameterInfo() {
    // Record the obs space name. Note that obsname_ is used early on so this function
    // needs to be called early in the ObsSpace constructor.
    obsname_ = obs_params_->top_level_.obsSpaceName;

    // Check the empty obs space action to see if we should continue with the save operation.
    // Want to do the check here for valid actions because we don't want to wait until the entire
    // DA job is completed just to find there is a fault in the obsdataout spec.
    create_empty_output_file_ = true;
    if (obs_params_->top_level_.obsDataOut.value() != boost::none) {
      const std::string emptyOspaceAction =
          obs_params_->top_level_.obsDataOut.value()->emptyOspaceAction.value();
      if (emptyOspaceAction == "create output") {
        create_empty_output_file_ = true;
      } else if (emptyOspaceAction == "skip output") {
        create_empty_output_file_ = false;
      } else {
        throw eckit::UserError("Unknown empty obs space action: " + emptyOspaceAction, Here());
      }
    }

    // Record if we are using the OSDF obs container. If so, limit the
    // input file type to HDF5 (H5File).
    // TODO(srh) In the future, we will want to allow other
    // input file types (e.g. ODB, BUFR).
    use_dataframe_ = obs_params_->top_level_.useDataFrame.value();

    // todo(SRH): Currently, when using the OSDF base writer, there is support for only:
    //   1. HDF5 output file
    //   2. multiple output files (one file per io pool task)
    // We need eventually support single file output and ODB output files.
    //
    // Make sure when using OSDF, that the output file type is HDF5, and throw an exception.
    // We want to catch this error as early as possible so we don't waste time
    // running the DA job only to have it fail at the end when trying to write the output.
    //
    // For now, we are treating the configuration of setting "multiple output files" to false
    // as a warning and the writer will print a warning message and forge ahead with
    // writing multiple files. So we are okay letting the "multiple output files"
    // setting pass through.
    if (use_dataframe_) {
      if (obs_params_->top_level_.obsDataOut.value() != boost::none) {
        const ObsDataOutParameters obsDataOutParams =
                                   *(obs_params_->top_level_.obsDataOut.value());
        if (obsDataOutParams.engine.value().engineParameters.value().type.value() != "H5File"
            && obsDataOutParams.engine.value().engineParameters.value().type.value() != "ODB") {
          throw eckit::UserError(
            "When using the OSDF obs container, the output file type must be H5File or ODB",
            Here());
        }
      }
    }
}

// -----------------------------------------------------------------------------
std::vector<eckit::LocalConfiguration> ObsSpace::expandInputFileConfigs(
                                           const ObsDataInParameters & obsDataInParams) {
    // If we have a generator backend, then we just want a single entry in the
    // list of obsDataInConfigs. Otherwise (file backend) we want to expand
    // the obsfile and obsfiles specs into a list of configs (one for each
    // file).
    std::vector<eckit::LocalConfiguration> obsDataInConfigs;
    if (obsDataInParams.isFileBackend()) {
      // File backend.
      // Form a list (vector) of input files. Simply concatenate the "obsfile" and
      // "obsfiles" specs in the "obsdatain" config.
      eckit::LocalConfiguration origOdataInConfig;
      obsDataInParams.serialize(origOdataInConfig);

      // The default for the obsfile spec is an empty string, and the default
      // for obsfiles is an empty vector.
      std::string obsFileSpec;
      if (origOdataInConfig.has("engine.obsfile")) {
          obsFileSpec = origOdataInConfig.getString("engine.obsfile");
      }
      std::vector<std::string> obsFileListSpec(0);
      if (origOdataInConfig.has("engine.obsfiles")) {
          // The serialization of the ObsDataInParameters object will
          // always create the obsfiles entry in the config, so we need
          // to extract it first and then see if it has any entries.
          obsFileListSpec = origOdataInConfig.getStringVector("engine.obsfiles");
      }

      // Make sure one and only one of "obsfile" and "obsfiles" is specified
      // "specified" means not the default value
      const bool haveObsFile = (obsFileSpec.size() > 0);
      const bool haveObsFiles = (obsFileListSpec.size() > 0);

      if (!haveObsFile && !haveObsFiles) {
          // Neither were specified
          std::string errMsg =
              std::string("Must specify at least one of 'obsfile' or 'obsfiles' ") +
              std::string("with the 'obsdatain' configuration");
          throw(eckit::Exception(errMsg, Here()));
      } else if (haveObsFile && haveObsFiles) {
          // both were specfied
          std::string errMsg =
              std::string("Must specify one and only one of 'obsfile' or 'obsfiles' ") +
              std::string("with the 'obsdatain' configuration");
          throw(eckit::Exception(errMsg, Here()));
      }

      // We have either obsfile or obsfiles specified at this point
      std::vector<std::string> fileList;
      if (haveObsFile) {
          fileList.push_back(obsFileSpec);
      } else {
          // have obsfiles
          fileList.insert(fileList.end(), obsFileListSpec.begin(), obsFileListSpec.end());
      }

      // Form a list of configurations using each file in fileList once (obsfile spec)
      for (auto & fileName : fileList) {
        // Use the existing obsdatain config as a template for the vector of configs.
        // Use the "obsfile" config to specify one file at a time.
        eckit::LocalConfiguration tempOdataInConfig = origOdataInConfig;
        if (tempOdataInConfig.has("engine.obsfiles")) {
          tempOdataInConfig.set("engine.obsfiles", std::vector<std::string>(0));
        }
        tempOdataInConfig.set("engine.obsfile", fileName);
        obsDataInConfigs.push_back(tempOdataInConfig);
      }
    } else {
      // Generator backend.
      obsDataInConfigs.resize(1);
      obsDataInParams.serialize(obsDataInConfigs[0]);
    }
    return obsDataInConfigs;
}


// -----------------------------------------------------------------------------
void ObsSpace::resizeLocation(const Dimensions_t LocationSize, const bool append) {
    Variable LocationVar = obs_group_->vars.open(dim_info_.get_dim_name(ObsDimensionId::Location));
    Dimensions_t LocationResize;
    if (append) {
        LocationResize = LocationVar.getDimensions().dimsCur[0] + LocationSize;
    } else {
        LocationResize = LocationSize;
    }
    obs_group_->resize(
        { std::pair<Variable, Dimensions_t>(LocationVar, LocationResize) });
}

// -----------------------------------------------------------------------------
template<typename VarType>
void ObsSpace::loadVar(const std::string & group, const std::string & name,
                       const std::vector<int> & sliceSelect,
                       std::vector<VarType> & varValues,
                       bool skipDerived) const {
    std::string nameToUse;
    std::string groupToUse;
    std::vector<int> sliceSelectToUse;
    if (use_dataframe_) {
        // Figure out the name, group and sliceSelect that will be necessary to read
        // the proper columns. Note that an empty canonical suffixList means all
        // channels when a variable has channels (and is meaningless when a variable
        // does not have channels).
        std::string canonicalName;
        std::vector<int> canonicalSuffixList;
        genCanonicalNameAndSuffixList(
                        name, sliceSelect, canonicalName, canonicalSuffixList);

        const std::string derivedColumnName =
            fullVarName(std::string("Derived") + group, canonicalName);
        const std::string columnName = fullVarName(group, canonicalName);
        // Determine the variable's slice dimension, if any. Check the Derived
        // group first (unless skipping derived). An empty name means the variable has no second
        // dimension. This generalizes the former Channel-only handling to any broadcast dimension
        // (Channel, Level, nfactors, ...).
        std::string sliceDimName;
        if (!skipDerived) sliceDimName =
            osdfMetadata_.varSliceDimName(derivedColumnName);
        if (sliceDimName.empty()) sliceDimName =
            osdfMetadata_.varSliceDimName(columnName);
        const bool varHasSliceDim = !sliceDimName.empty();

        if (varHasSliceDim) {
            // variable has a slice dimension so we want to use the canonical name and the
            // canonical suffix list. If the canonical suffix list is empty, then we want to
            // replace it with the variable's full list of slice dimension index values.
            nameToUse = canonicalName;
            if (canonicalSuffixList.empty()) {
                sliceSelectToUse = osdfMetadata_.getDimNums(sliceDimName);
            } else {
                sliceSelectToUse = canonicalSuffixList;
            }
        } else {
            // No registered slice dimension. Per the OSDF storage scheme, a variable
            // dimensioned only by Location is stored and accessed verbatim by its full
            // name -- even when that name happens to end in a numeric suffix. It must not
            // be routed through the per-slice selection logic.
            splitSliceSuffix(group, name, sliceSelect, nameToUse, sliceSelectToUse, skipDerived);
            // A 1-D variable is read whole (see the getColumn call below), so any residual
            // slice selection is meaningless here.
            sliceSelectToUse = { };
        }

        // Resolve group vs derived group
        groupToUse = this->groupToUse(group, nameToUse, skipDerived);

        // At this point, we should have the variable name with the channel
        // suffix removed, and a non-empty channel select list with all of
        // the channels that are to be read. Simply walk through the
        // list of slices and read them in one-by-one and copy the values
        // appropriately to the output varValues.
        std::size_t numLocs = 0;
        const std::size_t numSlices = sliceSelectToUse.size();
        const std::string groupVarName = fullVarName(groupToUse, nameToUse);
        if (varHasSliceDim) {
            // Slice-dim-only variables (dimNames == {"<dim>"}) return numSlices values.
            // Location x <dim> variables return numLocs * numSlices values.
            const bool isSliceDimOnly =
                (osdfMetadata_.getVarDimNames(groupVarName).size() == 1);
            for (std::size_t i = 0; i < numSlices; ++i) {
                // Read in the column corresponding to the i-th slice
                std::vector<VarType> singleChanData;
                osdf_->getColumn(
                    ioda::osdfSliceColumnName(groupVarName, sliceSelectToUse[i]),
                    singleChanData);

                // If on the first iteration, resize the output vector
                // and set up the number of locations for the indexing
                // into the output vector.
                if (i == 0) {
                    numLocs = singleChanData.size();
                    varValues.resize(isSliceDimOnly ? numSlices : numLocs * numSlices);
                }

                // Place the single slice data into the output vector
                if (isSliceDimOnly) {
                    // All rows in the column hold the same value; take the first when present.
                    varValues[i] = singleChanData.empty() ? util::missingValue<VarType>()
                                                          : singleChanData[0];
                } else {
                    for (std::size_t j = 0; j < numLocs; ++j) {
                        const size_t indx = i + (j * numSlices);
                        varValues[indx] = singleChanData[j];
                    }
                }
            }
        } else {
            // Var does not have a slice dimension
            osdf_->getColumn(groupVarName, varValues);
        }
    } else {
        // Using an ObsGroup

        // For backward compatibility, recognize and handle appropriately variable names with
        // channel suffixes.
        splitSliceSuffix(group, name, sliceSelect, nameToUse, sliceSelectToUse);

        // Prefer variables from Derived* groups.
        const std::string groupToUse = this->groupToUse(group, nameToUse, skipDerived);

        // Try to open the variable.
        ioda::Variable var = obs_group_->vars.open(fullVarName(groupToUse, nameToUse));

        const std::string ChannelVarName = this->get_dim_name(ObsDimensionId::Channel);
        const std::string LayerVarName   = this->get_dim_name(ObsDimensionId::Layer);

        // In the following code, assume that if a variable has a second dimension it is
        // either Channel (radiance) or Layer (retrieval). So far [ Location, Channel, Layer ] (3D)
        // so far has not been seen. If both dimensions happen to be present in the file,
        // Channel is picked in preference to Layer.
        if (obs_group_->vars.exists(ChannelVarName) || obs_group_->vars.exists(LayerVarName)) {
            const std::string DimVarName = obs_group_->vars.exists(ChannelVarName)
                                           ? ChannelVarName : LayerVarName;
            const Variable DimVar = obs_group_->vars.open(DimVarName);
            if (var.getDimensions().dimensionality > 1) {
                if (var.isDimensionScaleAttached(1, DimVar) &&
                (sliceSelectToUse.size() > 0)) {
                    // This variable has Channel or Layer as the second dimension, and slice
                    // selection has been specified. Build selection objects based on the
                    // slice index numbers. For now, select all locations (first dimension).
                    const std::size_t sliceDimIndex = 1;
                    Selection memSelect;
                    Selection obsGroupSelect;
                    const std::size_t numElements = createSliceSelections(
                        var, sliceDimIndex, sliceSelectToUse, memSelect, obsGroupSelect);
                    var.read<VarType>(varValues, memSelect, obsGroupSelect);
                    varValues.resize(numElements);
                } else {
                    var.read<VarType>(varValues);
                }
            } else {
                var.read<VarType>(varValues);
            }
        } else {
            var.read<VarType>(varValues);
        }
    }
}

// -----------------------------------------------------------------------------
template <typename VarType>
void ObsSpace::saveVar(const std::string& group, std::string name,
                       const std::vector<VarType>& varValues,
                       const std::vector<std::string>& dimList,
                       const std::string& unit) {
    // For backward compatibility, recognize and handle appropriately variable names with
    // channel suffixes.

    std::vector<int> slices;

    if (use_dataframe_) {
        const std::size_t numLocs = this->nlocs();

        // The variable's slice dimension, if any, comes from the caller's dimList.
        // Generalizes the former Channel-only handling to any broadcast dimension.
        std::string sliceDimName;
        if (dimList.size() == 1 && dimList[0] != "Location") {
            sliceDimName = dimList[0];
        } else if (dimList.size() > 1) {
            sliceDimName = dimList[1];
        }
        const bool varHasSliceDim = !sliceDimName.empty();

        // strip off the "_n" suffix from name if it exists. A non-empty sliceSelect means the
        // caller is writing a single slice (suffixed name), whose data spans only that one slice.
        std::string baseName;
        std::vector<int> sliceSelect;
        splitSliceSuffix(group, name, { }, baseName, sliceSelect);
        const bool writingSingleSlice = !sliceSelect.empty();

        // Attempting to write a variable of dimension [Location] with
        // a numeric suffix (e.g. X_1) when a 2D variable of the base
        // name (e.g. X) exists causes a collision. This guard prevents
        // the first column of X being overwritten by X1.
        if (!varHasSliceDim) {
            std::string unsuffixedName;
            int sliceNumber;
            bool varHasSuffix
              = extractChannelSuffixIfPresent(name, unsuffixedName, sliceNumber);
            bool unsuffixedHasSliceDims
              = !osdfMetadata_.varSliceDimName(fullVarName(group, unsuffixedName)).empty();
            bool osdfHasUnsuffixed = osdf_->hasColumn(fullVarName(group, name));

            if (varHasSuffix && unsuffixedHasSliceDims && osdfHasUnsuffixed) {
              throw eckit::UserError("Variable " + fullVarName(group, name)
                                       + " collides with a slice of "
                                       + fullVarName(group, unsuffixedName),
                                     Here());
            }
        }

        // Writing a suffixed name whose base is already a variable with no slice dimension is
        // a collision: the suffix reads back as a slice selector on a variable that has no
        // slices. Reject it rather than letting the create step below
        // build a second, slice-shaped variable alongside the existing one.
        if (varHasSliceDim && writingSingleSlice) {
            const std::string baseFullName = fullVarName(group, baseName);
            if (osdf_->hasColumn(baseFullName) &&
                osdfMetadata_.varSliceDimName(baseFullName).empty()) {
                throw eckit::UserError("Variable " + baseFullName + " is not indexed by " +
                                       sliceDimName + " numbers", Here());
            }
            // The suffix names the slice's column directly. A suffix that names no column
            // of an existing variable is a nonexistent slice. Reject it rather than letting
            // the create step below try to re-create the variable's columns.
            if (!osdfColumnsFor(group, baseName).empty() &&
                !osdf_->hasColumn(fullVarName(group, name))) {
                throw eckit::BadParameter("Variable " + baseFullName + " has no " +
                    sliceDimName + " slice " + std::to_string(sliceSelect[0]), Here());
            }
        }

        // Register a brand-new slice dimension (one that was never in the input file and is
        // therefore not yet registered) with synthetic index values, deriving n from the data.
        // Any dimension other than Channel gets 1..n. A new Channel dimension has no channel
        // numbers to use, and it is assigned 0..n-1 numbering. This gives the selection
        // mechanism (numeric suffix / sliceSelect) index values to work with. Only do this
        // for a full-variable write (no per-slice suffix), where the data spans the entire
        // slice dimension - a single-slice write cannot determine the dimension's full size.
        // This supports creating a new slice dimension on the OSDF (dataframe) backend only;
        // the ObsGroup backend does not.
        if (varHasSliceDim && !osdfMetadata_.hasDim(sliceDimName) &&
                                                         !writingSingleSlice) {
            // n is the number of unique values in the slice dimension.
            std::size_t n = 0;
            if (dimList.size() == 1) {
                // 1D variable, no repeated values
                n = varValues.size();
            } else if (numLocs > 0) {
                // 2D variable, repeated values for each location
                n = varValues.size() / numLocs;
            }
            if (n == 0) {
                throw eckit::BadValue("ObsSpace::saveVar: cannot infer the size of new "
                    "dimension '" + sliceDimName + "' (no data / zero locations); register "
                    "the dimension before creating the variable", Here());
            }
            std::vector<int> synth(n);
            const int firstNum = (sliceDimName == get_dim_name(ObsDimensionId::Channel)) ? 0 : 1;
            std::iota(synth.begin(), synth.end(), firstNum);
            osdfMetadata_.setDimNums(sliceDimName, synth);
        }
        const std::size_t numSlices =
            varHasSliceDim ? osdfMetadata_.getDimNums(sliceDimName).size() : 1;

        // Missing values for creation of columns
        const std::vector<VarType> missingValues(numLocs, util::missingValue<VarType>());

        // First create the variable if it doesn't exist.
        if (!this->has(group, name)) {
            if (varHasSliceDim) {
                // Walk through the slice dimension's index values and create
                // new columns for every slice.
                const std::string fullName = fullVarName(group, baseName);
                for (int sliceIdx : osdfMetadata_.getDimNums(sliceDimName)) {
                    const std::string varName = fullName + std::string("_") +
                                                std::to_string(sliceIdx);
                    osdf_->appendNewColumn(varName, missingValues, unit);
                }

                osdfMetadata_.addVarDimNames(fullName, dimList);
            } else {
                // Use name as is and create a single column
                const std::string fullName = fullVarName(group, name);
                osdf_->appendNewColumn(fullName, missingValues, unit);
            }

            // If we just created a new variable inside the ObsValue group,
            // then increment the variable count
            if (group == "ObsValue") {
                osdfMetadata_.incrNumVars();
            }
        }

        // Write the data to the variable
        if (varHasSliceDim) {
            int sliceIdxTmp;
            const bool varHasSuffix = extractChannelSuffixIfPresent(name, baseName, sliceIdxTmp);
            const bool isSliceDimOnly = (dimList.size() == 1);
            if (varHasSuffix) {
                // Name had an "_n" suffix, writing to a single slice.
                // For slice-dim-only variables, varValues holds one value; broadcast
                // it across all locations in the column.
                if (!varValues.empty()) {
                    const std::string fullName = fullVarName(group, name);
                    if (isSliceDimOnly) {
                        osdf_->setColumn(fullName,
                                         std::vector<VarType>(numLocs, varValues[0]));
                    } else {
                        osdf_->setColumn(fullName, varValues);
                    }
                }
            } else {
                // Name did not have a suffix, writing to the entire set of columns.
                // For slice-dim-only variables, varValues has numSlices elements and each
                // OSDF column is filled with the constant value for that slice.
                // For Location x <dim> variables, varValues has numLocs * numSlices
                // elements and is unpacked with the standard index formula.
                const std::string fullName = fullVarName(group, name);
                const std::vector<int> & slices = osdfMetadata_.getDimNums(sliceDimName);
                for (std::size_t i = 0; i < slices.size(); ++i) {
                    const std::string varName = fullName + std::string("_") +
                                                std::to_string(slices[i]);
                    std::vector<VarType> columnData;
                    if (isSliceDimOnly) {
                        columnData.assign(numLocs, varValues[i]);
                    } else {
                        columnData.resize(numLocs);
                        for (std::size_t j = 0; j < numLocs; ++j) {
                            const std::size_t indx = i + (j * numSlices);
                            columnData[j] = varValues[indx];
                        }
                    }
                    if (!columnData.empty()) {
                        osdf_->setColumn(varName, columnData);
                    }
                }
            }

        } else {
            // No slice dimension, use name as is
            if (!varValues.empty()) {
                const std::string fullName = fullVarName(group, name);
                osdf_->setColumn(fullName, varValues);
            }
        }
    } else {
        // ObsGroup container
        const std::string ChannelVarName = this->get_dim_name(ObsDimensionId::Channel);
        if (group != "MetaData" && obs_group_->vars.exists(ChannelVarName)) {
            // If the variable does not already exist and its name ends with an underscore followed
            // by a number, interpret the latter as a channel number selecting a slice of the
            // "Channel" dimension.
            std::string nameToUse;
            splitSliceSuffix(group, name, {}, nameToUse, slices);
            name = std::move(nameToUse);
        }

        const std::string fullName = fullVarName(group, name);

        std::vector<std::string> dimListToUse = dimList;
        if (!obs_group_->vars.exists(fullName) && !slices.empty()) {
            // Append "channels" to the dimensions list if not already present.
            const size_t sliceDimIndex =
                std::find(dimListToUse.begin(), dimListToUse.end(), ChannelVarName) -
                dimListToUse.begin();
            if (sliceDimIndex == dimListToUse.size())
                dimListToUse.push_back(ChannelVarName);
        }
        if (group == "MetaData") {
            // For metadata variables, we want to make sure the dimensions are just
            // the Location dimension since the metadata variables are ecpected to be
            // only dimensioned by Location.
            dimListToUse = { this->get_dim_name(ObsDimensionId::Location) };
        }
        Variable var = openCreateVar<VarType>(fullName, dimListToUse);

        if (slices.empty()) {
            var.write<VarType>(varValues);
        } else {
            // Find the index of the Channel dimension
            const Variable ChannelVar = obs_group_->vars.open(ChannelVarName);
            const std::vector<std::vector<Named_Variable>> dimScales =
                var.getDimensionScaleMappings({Named_Variable(ChannelVarName, ChannelVar)});
            const size_t sliceDimIndex = std::find_if(dimScales.begin(), dimScales.end(),
                                                [](const std::vector<Named_Variable> &x)
                                                { return !x.empty(); }) - dimScales.begin();
            if (sliceDimIndex == dimScales.size())
                throw eckit::UserError("Variable " + fullName +
                                    " is not indexed by channel numbers", Here());

            Selection memSelect;
            Selection obsGroupSelect;
            createSliceSelections(var, sliceDimIndex, slices,
                                    memSelect, obsGroupSelect);
            var.write<VarType>(varValues, memSelect, obsGroupSelect);
        }
    }  // if (use_dataframe_)
}

// -----------------------------------------------------------------------------

std::size_t ObsSpace::createSliceSelections(const Variable & variable,
                                             std::size_t sliceDimIndex,
                                             const std::vector<int> & slices,
                                             Selection & memSelect,
                                             Selection & obsGroupSelect) const {
    // Create a vector with the channel indices corresponding to
    // the channel numbers that have been requested.
    std::vector<Dimensions_t> chanIndices;
    chanIndices.reserve(slices.size());
    for (std::size_t i = 0; i < slices.size(); ++i) {
        auto ichan = dim_info_.getChanNumToIndexMap().find(slices[i]);
        if (ichan != dim_info_.getChanNumToIndexMap().end()) {
            chanIndices.push_back(ichan->second);
        } else {
            throw eckit::BadParameter("Selected channel number " +
                std::to_string(slices[i]) + " does not exist.", Here());
        }
    }

    // Form index style selection for selecting channels
    std::vector<Dimensions_t> varDims = variable.getDimensions().dimsCur;
    std::vector<std::vector<Dimensions_t>> dimSelects(varDims.size());
    Dimensions_t numElements = 1;
    for (std::size_t i = 0; i < varDims.size(); ++i) {
        if (i == sliceDimIndex) {
            // channels are the second dimension
            numElements *= chanIndices.size();
            dimSelects[i] = chanIndices;
        } else {
            numElements *= varDims[i];
            std::vector<Dimensions_t> allIndices(varDims[i]);
            std::iota(allIndices.begin(), allIndices.end(), 0);
            dimSelects[i] = allIndices;
        }
    }

    std::vector<Dimensions_t> memStarts(1, 0);
    std::vector<Dimensions_t> memCounts(1, numElements);
    memSelect.extent(memCounts)
             .select({SelectionOperator::SET, memStarts, memCounts});

    // If numElements is zero, can't use the dimension selection style for
    // the ObsStore backend. In this case use a hyperslab style selection with
    // zero counts along each dimension which will produce the desired effect
    // (of the selection specifying zero elements).
    if (numElements == 0) {
        // hyperslab style selection
        std::vector<Dimensions_t> obsGroupStarts(varDims.size(), 0);
        std::vector<Dimensions_t> obsGroupCounts(varDims.size(), 0);
        obsGroupSelect.extent(varDims)
                      .select({SelectionOperator::SET, obsGroupStarts, obsGroupCounts});
    } else {
        // dimension style selection
        obsGroupSelect.extent(varDims)
                      .select({SelectionOperator::SET, 0, dimSelects[0]});
        for (std::size_t i = 1; i < dimSelects.size(); ++i) {
            obsGroupSelect.select({SelectionOperator::AND, i, dimSelects[i]});
        }
    }

    return numElements;
}

// -----------------------------------------------------------------------------
template<typename VarType>
Variable ObsSpace::openCreateVar(const std::string & varName,
                                 const std::vector<std::string> & varDimList) {
    Variable var;
    if (obs_group_->vars.exists(varName)) {
        var = obs_group_->vars.open(varName);
    } else {
        // Create a vector of the dimension variables
        std::vector<ioda::Dimensions_t> chunkDims;
        std::vector<Variable> varDims;
        for (auto & dimName : varDimList) {
            Variable dimVar = obs_group_->vars.open(dimName);
            if (dimName == "Location") {
                chunkDims.push_back(
                    VarUtils::getLocationChunkSize(obs_src_stats_.gNlocs));
            } else {
                chunkDims.push_back(dimVar.getDimensions().dimsCur[0]);
            }
            varDims.push_back(dimVar);
        }

        // Create the variable. Use the JEDI internal missing value marks for
        // fill values.
        VarType fillVal = util::missingValue<VarType>();
        VariableCreationParameters params;
        params.chunk = true;
        params.setChunks(chunkDims);
        params.compressWithGZIP();
        params.setFillValue<VarType>(fillVal);

        var = obs_group_->vars.createWithScales<VarType>(varName, varDims, params);
    }
    return var;
}

// -----------------------------------------------------------------------------
void ObsSpace::fillChanNumToIndexMap() {
    // If there is a channels or layers dimension, load up the channel number to index map
    // for channel/layer selection feature.
    const std::string ChannelVarName = this->get_dim_name(ObsDimensionId::Channel);
    const std::string LayerVarName   = this->get_dim_name(ObsDimensionId::Layer);
    std::vector<int> chanNumbers;

    if (use_dataframe_) {
        // OSDF container
        chanNumbers = osdfMetadata_.getDimNums("Channel");
    } else if (obs_group_->vars.exists(ChannelVarName) || obs_group_->vars.exists(LayerVarName)) {
        // ObsGroup container — Channel or Layer dimension
        if (obs_group_->vars.exists(ChannelVarName)) {
            // Channel dimension: read actual channel numbers from the variable.
            Variable ChannelVar = obs_group_->vars.open(ChannelVarName);
            if (ChannelVar.isA<int>()) {
                ChannelVar.read<int>(chanNumbers);
            } else if (ChannelVar.isA<float>()) {
                std::vector<float> floatChanNumbers;
                ChannelVar.read<float>(floatChanNumbers);
                ConvertVarType<float, int>(floatChanNumbers, chanNumbers);
            }
        } else {
            // Layer dimension: synthesize a sequential 1-based map {1->0, 2->1, ..., N->N-1}
            // so that YAML `layers: 1-N` can select individual layers by 1-based index.
            std::size_t nLayers = obs_group_->vars.open(LayerVarName).getDimensions().dimsCur[0];
            chanNumbers.resize(nLayers);
            std::iota(chanNumbers.begin(), chanNumbers.end(), 1);
        }
    }
    // Record the channel number to index mapping. If you have chanNumbers
    // set to [ 1, 3, 5, 7 ], then the mapping we are recording is
    //     chan number  ->   index
    //         1               0
    //         3               1
    //         5               2
    //         7               3
    dim_info_.setChanNumToIndexMap(chanNumbers);
}

// -----------------------------------------------------------------------------
void ObsSpace::splitSliceSuffix(const std::string & group, const std::string & name,
                               const std::vector<int> & sliceSelect, std::string & nameToUse,
                               std::vector<int> & sliceSelectToUse,
                               bool skipDerived) const {
    nameToUse = name;
    sliceSelectToUse = sliceSelect;
    // For backward compatibility, recognize and handle appropriately variable names with
    // channel suffixes.
    if (sliceSelect.empty() && !strictHas(group, name, skipDerived)) {
        int channelNumber;
        if (extractChannelSuffixIfPresent(name, nameToUse, channelNumber))
            sliceSelectToUse = {channelNumber};
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::categorizeObsVariables() {
    // Get list of observed variables
    // Either read from yaml list, use all variables in input file if 'obsdatain' is specified
    // or set to simulated variables if 'generate' is specified.
    const bool usingObsGenerator =
        ((obs_params_->top_level_.obsDataIn.value().engine.value()
                    .engineParameters.value().type.value() == "GenList") ||
        (obs_params_->top_level_.obsDataIn.value().engine.value()
                    .engineParameters.value().type.value() == "GenRandom"));

    if (obs_params_->top_level_.ObservedVars.value().size()
            + obs_params_->top_level_.derivedSimVars.value().size() != 0) {
        // Read from yaml
        obsvars_ = obs_params_->top_level_.ObservedVars;
    } else if (usingObsGenerator) {
        obsvars_ = obs_params_->top_level_.simVars;
    } else {
        if (this->strictHas("ObsValue")) {
            // Have an ObsValue group that came from the file. Get the list of
            // variables that exist in the ObsValue group.
            std::vector<std::string> allObsVars;
            if (use_dataframe_) {
                // OSDF container
                // Grab the column names with the channel suffixes stripped off and
                // trim down to only those with "ObsValue/" prefix on their names.
                std::set<std::string> uniqueObsVars;
                const std::vector<std::string> colsMinusChanSuffixes =
                    osdfColNamesWithoutChanSuffixes(*osdf_, osdfMetadata_);
                for (auto colName : colsMinusChanSuffixes) {
                    const std::vector<std::string> tokens = ioda::splitString(colName, '/');
                    if (tokens[0] == "ObsValue") {
                        uniqueObsVars.insert(tokens[1]);
                    }
                }
                allObsVars.assign(uniqueObsVars.begin(), uniqueObsVars.end());
            } else {
                // ObsGroup container
                const Group obsValueGroup = obs_group_->open("ObsValue");
                allObsVars = obsValueGroup.listObjects<ObjectType::Variable>(false);
            }
            // ToDo (JAW): Get the channels from the input file (currently using the ones from
            //             simVars)
            std::vector<int> channels = obs_params_->top_level_.simVars.value().channels();
            oops::ObsVariables obsVars(allObsVars, channels);
            obsvars_ = obsVars;
        } else {
            // Don't have an ObsValue group (rare), get the list from the simulated
            // variables list.
            obsvars_ = obs_params_->top_level_.simVars;
        }
    }

    // Store the intial list of variables read from the yaml of input file.
    initial_obsvars_ = obsvars_;

    // Add derived varible names to observed variables list
    if (obs_params_->top_level_.derivedSimVars.value().size() != 0) {
        // As things stand, this assert cannot fail, since both variables take the list of
        // channels from the same "channels" YAML option.
        ASSERT(obs_params_->top_level_.derivedSimVars.value().channels() == obsvars_.channels());
        obsvars_ += obs_params_->top_level_.derivedSimVars;
        derived_obsvars_ = obs_params_->top_level_.derivedSimVars;
    }

    // Get list of variables to be simulated
    assimvars_ = obs_params_->top_level_.simVars;


    oops::Log::info() << this->obsname() << " processed vars: " << obsvars_ << std::endl;
    oops::Log::info() << this->obsname() << " assimilated vars: " << assimvars_ << std::endl;

    for (size_t jv = 0; jv < assimvars_.size(); ++jv) {
        if (!obsvars_.has(assimvars_[jv])) {
            throw eckit::UserError(assimvars_[jv] + " is specified as a simulated variable"
                                    " but it has not been specified as an observed or"
                                    " a derived variable." , Here());
        }
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::buildRecIdx() {
    if (this->obs_sort_var() != "") {
        // Fill the recidx_ map with indices that represent each group, while the list
        // of indices within each of the groups is sorted according to the obs space
        // configuration. This is typically used to group obs into individual
        // radiosonde soundings, and have each sounding sorted along the vertical
        // (ie, pressure or height).
        buildSortedObsGroups();
        recidx_is_sorted_ = true;
    } else {
        // Fill the recidx_ map with indices that represent each group, but are not
        // sorted. This is done so the recidx_ structure can be used to walk
        // through the individual groups. For example, this can be used to calculate
        // RMS values for each group.
        buildRecIdxUnsorted();
        recidx_is_sorted_ = false;
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::buildSortedObsGroups() {
    typedef std::map<std::size_t, std::vector<std::pair<float, std::size_t>>> TmpRecIdxMap;
    typedef TmpRecIdxMap::iterator TmpRecIdxIter;

    const float missingFloat = util::missingValue<float>();
    const util::DateTime missingDateTime = util::missingValue<util::DateTime>();
    const MissingSortValueTreatment missingSortValueTreatment =
      obs_params_->top_level_.obsDataIn.value().obsGrouping.value().missingSortValueTreatment;

    // Get the sort variable from the data store, and convert to a vector of floats.
    std::size_t nlocs = this->nlocs();
    std::vector<float> SortValues(nlocs);
    std::vector<bool> sortValueMissing(nlocs, false);
    if (this->obs_sort_var() == "dateTime") {
        std::vector<util::DateTime> Dates(nlocs);
        get_db("MetaData", this->obs_sort_var(), Dates);
        for (std::size_t iloc = 0; iloc < nlocs; iloc++) {
            SortValues[iloc] = (Dates[iloc] - Dates[0]).toSeconds();
            if (Dates[iloc] == missingDateTime)
              sortValueMissing[iloc] = true;
        }
    } else {
        get_db(this->obs_sort_group(), this->obs_sort_var(), SortValues);
        for (std::size_t iloc = 0; iloc < nlocs; iloc++) {
          if (SortValues[iloc] == missingFloat)
            sortValueMissing[iloc] = true;
        }
    }

    // Construct a temporary structure to do the sorting, then transfer the results
    // to the data member recidx_.
    TmpRecIdxMap TmpRecIdx;
    // Indices of missing sort values for each record number.
    std::map<std::size_t, std::vector<std::size_t>> TmpRecIdx_missing;
    // Whether or not each location in a record has a missing sort value.
    std::map<std::size_t, std::vector<bool>> sortValueMissingInRecord;
    // Indicates whether a particular record has at least one missing sort value.
    std::map<std::size_t, bool> recordContainsAtLeastOneMissingSortValue;

    for (size_t iloc = 0; iloc < nlocs; iloc++) {
        const std::size_t recnum = obs_src_stats_.recNums[iloc];
        if (missingSortValueTreatment == MissingSortValueTreatment::SORT) {
          TmpRecIdx[recnum].push_back(std::make_pair(SortValues[iloc], iloc));
        } else if (missingSortValueTreatment == MissingSortValueTreatment::NO_SORT) {
          TmpRecIdx[recnum].push_back(std::make_pair(SortValues[iloc], iloc));
          if (sortValueMissing[iloc])
            recordContainsAtLeastOneMissingSortValue[recnum] = true;
        } else if (missingSortValueTreatment == MissingSortValueTreatment::IGNORE_MISSING) {
          if (sortValueMissing[iloc]) {
            TmpRecIdx_missing[recnum].push_back(iloc);
            sortValueMissingInRecord[recnum].push_back(true);
          } else {
            TmpRecIdx[recnum].push_back(std::make_pair(SortValues[iloc], iloc));
            sortValueMissingInRecord[recnum].push_back(false);
          }
        }
    }

    for (TmpRecIdxIter irec = TmpRecIdx.begin(); irec != TmpRecIdx.end(); ++irec) {
        // Check if any values of the sort variable in this profile are missing.
        // If so, do not proceed with the sort.
        if (missingSortValueTreatment == MissingSortValueTreatment::NO_SORT &&
            recordContainsAtLeastOneMissingSortValue[irec->first])
          continue;

        if (this->obs_sort_order() == "ascending") {
            sort(irec->second.begin(), irec->second.end());
        } else {
            // Use a lambda function to access the std::pair greater-than operator to
            // implement a descending order sort, ensuring the associated indices remain
            // in ascending order.
            sort(irec->second.begin(), irec->second.end(),
                        [](const std::pair<float, std::size_t> & p1,
                           const std::pair<float, std::size_t> & p2){
                   return (p2.first < p1.first ||
                           (!(p1.first < p2.first) && p2.second > p1.second));});
        }
    }

    // Copy indexing to the recidx_ data member.
    recidx_.clear();
    for (TmpRecIdxIter irec = TmpRecIdx.begin(); irec != TmpRecIdx.end(); ++irec) {
        const size_t recnum = irec->first;
        recidx_[recnum].resize(irec->second.size());
        if (missingSortValueTreatment == MissingSortValueTreatment::SORT ||
            missingSortValueTreatment == MissingSortValueTreatment::NO_SORT) {
          for (std::size_t iloc = 0; iloc < irec->second.size(); iloc++) {
            recidx_[recnum][iloc] = irec->second[iloc].second;
          }
        } else if (missingSortValueTreatment == MissingSortValueTreatment::IGNORE_MISSING) {
          // Locations with missing sort values in this record.
          const std::vector<std::size_t> locations_missing = TmpRecIdx_missing[recnum];
          // Locations with non-missing sort values in this record.
          const std::vector<std::pair<float, std::size_t>> locations_present = TmpRecIdx[recnum];
          // Whether or not sort values are missing at each location in this record.
          const std::vector<bool> sortValueMissingInThisRecord = sortValueMissingInRecord[recnum];
          recidx_[recnum].resize(sortValueMissingInThisRecord.size());
          // Indices of locations with a non-missing sort value.
          std::vector<std::size_t> locations_present_vector;
          for (std::size_t iloc = 0; iloc < locations_present.size(); ++iloc) {
            locations_present_vector.push_back(locations_present[iloc].second);
          }
          // Counts of missing and non-missing locations.
          std::size_t count_present = 0;
          std::size_t count_missing = 0;
          for (std::size_t iloc = 0; iloc < sortValueMissingInThisRecord.size(); ++iloc) {
            if (sortValueMissingInThisRecord[iloc]) {
              recidx_[recnum][iloc] = locations_missing[count_missing++];
            } else {
              recidx_[recnum][iloc] = locations_present_vector[count_present++];
            }
          }
        }
    }
}

// -----------------------------------------------------------------------------
void ObsSpace::buildRecIdxUnsorted() {
  recidx_.clear();
  std::size_t nlocs = this->nlocs();
  for (size_t iloc = 0; iloc < nlocs; iloc++) {
    recidx_[obs_src_stats_.recNums[iloc]].push_back(iloc);
  }
}

// -----------------------------------------------------------------------------
template <typename DataType>
void ObsSpace::extendVariable(Variable & extendVar,
                              const size_t upperBoundOnGlobalNumOriginalRecs) {
    // Read in variable data values. At this point the values will contain
    // the extended region filled with missing values. The read call will size
    // the varVals vector accordingly.
    std::vector<DataType> varVals;
    extendVar.read<DataType>(varVals);

    const size_t numOriginalLocs = nlocs();
    fillCompanionLocations(recidx_, upperBoundOnGlobalNumOriginalRecs,
                           gsl::span<const DataType>(varVals.data(),
                                                     varVals.data() + numOriginalLocs),
                           gsl::span<DataType>(varVals.data() + numOriginalLocs,
                                               varVals.data() + varVals.size()));

    // Write out values of the companion record.
    extendVar.write<DataType>(varVals);
}

// -----------------------------------------------------------------------------
void ObsSpace::extendObsSpace(const ObsExtendParameters & params) {
  // In this function we use the following terminology:
  // * The word 'original' refers to locations and records present in the ObsSpace before its
  //   extension.
  // * The word 'companion' refers to locations and records created when extending the ObsSpace.
  // * The word 'extended' refers to the original and companion locations and records taken
  //   together.
  // * The word 'local` refers to locations and records held on the current process.
  // * The word 'global` refers to locations and records held on any process.

  const int nlevs = params.companionRecordLength;

  const size_t numOriginalLocs = this->nlocs();
  const bool recordsExist = !this->obs_group_vars().empty();
  if (nlevs > 0 &&
      obs_src_stats_.gNlocs > 0 &&
      recordsExist) {
    // Identify the indices of all local original records.
    const std::set<size_t> uniqueOriginalRecs(obs_src_stats_.recNums.begin(),
                                              obs_src_stats_.recNums.end());

    // Find the largest global indices of locations and records in the original ObsSpace.
    // Increment them by one to produce the initial values for the global indices of locations
    // and records in the companion ObsSpace.

    // These are *upper bounds* on the global numbers of original locations and records
    // because the sequences of global location indices and records may contain gaps.
    size_t upperBoundOnGlobalNumOriginalLocs = 0;
    size_t upperBoundOnGlobalNumOriginalRecs = 0;
    if (numOriginalLocs > 0) {
      // The location indices on a rank need not ascend (e.g. OSDF with multiple input files),
      // so search for the largest rather than taking the last.
      upperBoundOnGlobalNumOriginalLocs = *std::max_element(obs_src_stats_.locIndices.begin(),
                                                            obs_src_stats_.locIndices.end()) + 1;
      upperBoundOnGlobalNumOriginalRecs = *uniqueOriginalRecs.rbegin() + 1;
    }
    dist_->max(upperBoundOnGlobalNumOriginalLocs);
    dist_->max(upperBoundOnGlobalNumOriginalRecs);

    // The replica distribution will be used to place each companion record on the same process
    // as the corresponding original record.
    std::shared_ptr<Distribution> replicaDist = createReplicaDistribution(
          commMPI_, dist_, obs_src_stats_.recNums);

    // Create companion locations and records.

    // Local index of a companion location. Note that these indices, like local indices of
    // original locations, start from 0.
    size_t companionLoc = 0;
    for (size_t originalRec : uniqueOriginalRecs) {
      ASSERT(dist_->isMyRecord(originalRec));
      const size_t companionRec = originalRec;
      const size_t extendedRec = upperBoundOnGlobalNumOriginalRecs + companionRec;
      obs_src_stats_.nrecs++;
      // recidx_ stores the locations belonging to each record on the local processor.
      std::vector<size_t> &locsInRecord = recidx_[extendedRec];
      for (int ilev = 0; ilev < nlevs; ++ilev, ++companionLoc) {
        const size_t extendedLoc = numOriginalLocs + companionLoc;
        const size_t globalCompanionLoc = originalRec * nlevs + ilev;
        const size_t globalExtendedLoc = upperBoundOnGlobalNumOriginalLocs + globalCompanionLoc;
        // Geographical position shouldn't matter -- the replica distribution is expected
        // to assign records to processors solely on the basis of their indices.
        replicaDist->assignRecord(companionRec, globalCompanionLoc, eckit::geometry::Point2());
        ASSERT(replicaDist->isMyRecord(companionRec));
        obs_src_stats_.recNums.push_back(extendedRec);
        obs_src_stats_.locIndices.push_back(globalExtendedLoc);
        locsInRecord.push_back(extendedLoc);
      }
    }
    replicaDist->computePatchLocs();

    const size_t numCompanionLocs = companionLoc;
    const size_t numExtendedLocs = numOriginalLocs + numCompanionLocs;

    // Extend all existing vectors with missing values, excepting those that have been
    // selected to be filled with non-missing values. By default, some spatial and
    // temporal coordinates are filled in this way.
    //
    // The two container backends (ObsGroup and OSDF) do this differently:
    //   * ObsGroup: resize the Location dimension (which extends every variable
    //     attached to Location, padding with missing values), then post-process the
    //     non-missing-extended variables in place.
    //   * OSDF: build a companion frame holding only the new rows (initialized to
    //     missing, with non-missing-extended variables filled from the corresponding
    //     original records), then append it to the existing frame. IFrame has no
    //     row-resize API, so the new-rows-as-frame approach replaces the resize.
    const std::vector <std::string> &nonMissingExtendedVars = params.nonMissingExtendedVars;
    if (use_dataframe_) {
      // Collect the fully-qualified column names that should be filled with
      // non-missing values in the companion rows.
      std::set<std::string> nonMissingExtendedFullNames;
      for (const auto & varName : nonMissingExtendedVars) {
        nonMissingExtendedFullNames.insert(fullVarName("MetaData", varName));
      }

      // Build a companion frame of the same type as osdf_, populated with one row
      // per companion location. Iterating uniqueOriginalRecs in the same order as
      // the bookkeeping loop above guarantees that companion-row positions line up
      // with the extendedLoc values recorded in recidx_/locIndices.
      std::unique_ptr<osdf::IFrame> companionOsdf = osdf::createIFrame(osdf_->frameType());
      const std::vector<std::string> existingColumns = osdf_->columnNames();
      for (const std::string & colName : existingColumns) {
        const osdf::consts::eDataTypes colType = osdf_->getColumnType(colName);
        const std::string unit = osdf_->getColumnUnits(colName);
        osdf::FrameUtils::callWithSupportedType(colType, [&](auto typeDiscriminator) {
          using T = decltype(typeDiscriminator);
          const T missing = util::missingValue<T>();
          std::vector<T> companionValues(numCompanionLocs, missing);

          if (nonMissingExtendedFullNames.count(colName) > 0) {
            // For each original record, find the first non-missing value in the
            // original locations and broadcast it across the nlevs companion rows
            // belonging to the corresponding companion record.
            std::vector<T> originalValues;
            osdf_->getColumn(colName, originalValues);
            fillCompanionLocations(recidx_, upperBoundOnGlobalNumOriginalRecs,
                                   gsl::span<const T>(originalValues),
                                   gsl::span<T>(companionValues));
          }
          companionOsdf->appendNewColumn(colName, companionValues, unit);
        });
      }

      {
        // Copy global indices of companion locations from obs_src_stats_.locIndices to the
        // sourceLocationIndices column.
        std::vector<int> companionSourceLocationIndices;
        companionOsdf->getColumn("sourceLocationIndices", companionSourceLocationIndices);
        for (size_t companionLoc = 0; companionLoc < numCompanionLocs; ++companionLoc) {
          const size_t extendedLoc = numOriginalLocs + companionLoc;
          companionSourceLocationIndices[companionLoc] = obs_src_stats_.locIndices[extendedLoc];
        }
        companionOsdf->setColumn("sourceLocationIndices", companionSourceLocationIndices);
      }

      // Append the companion rows. IFrame::append places the new rows directly
      // after the existing rows, matching the extendedLoc indices already pushed
      // onto locIndices/recidx_.
      osdf_->append(companionOsdf);
    } else {
      // Extend the Location dimension; this grows every Location-indexed variable
      // and fills the new entries with missing values.
      // Second argument (bool) to resizeLocation tells function:
      //       true -> append the amount in first argument to the existing size
      //      false -> reset the existing size to the amount in the first argument
      this->resizeLocation(numExtendedLocs, false);

      // Copy global indices of companion locations from obs_src_stats_.locIndices to the Location
      // variable.
      assignLocationValues();

      // Post-process the variables selected for non-missing extension.
      for (auto & varName : nonMissingExtendedVars) {
        // It is implied that these variables are in the MetaData group
        const std::string groupName = "MetaData";
        const std::string fullVname = fullVarName(groupName, varName);
        if (obs_group_->vars.exists(fullVname)) {
          // Note Location at this point holds the original size before extending.
          // The numOriginalLocs argument passed to extendVariable indicates where
          // to start filling.
          Variable extendVar = obs_group_->vars.open(fullVname);
          VarUtils::forAnySupportedVariableType(
                extendVar,
                [&](auto typeDiscriminator) {
                    typedef decltype(typeDiscriminator) T;
                    extendVariable<T>(extendVar, upperBoundOnGlobalNumOriginalRecs);
                },
                VarUtils::ThrowIfVariableIsOfUnsupportedType(fullVname));
        }
      }
    }

    // Update the Location dim size before put_db. The OSDF put_db path uses
    // nlocs() to size newly created columns, so it must see the extended size.
    // The ObsGroup put_db path doesn't depend on dim_info_, so this is harmless
    // there.
    dim_info_.set_dim_size(ObsDimensionId::Location, numExtendedLocs);

    // Fill extendedObsSpace with 0, which indicates the standard section of the ObsSpace,
    // and 1, which indicates the extended section.
    std::vector <int> extendedObsSpace(numExtendedLocs, 0);
    std::fill(extendedObsSpace.begin() + numOriginalLocs, extendedObsSpace.end(), 1);
    // Save extendedObsSpace for use in filters.
    put_db("MetaData", "extendedObsSpace", extendedObsSpace, {"Location"});

    // Calculate the number of newly created locations on all processes (counting those
    // held on multiple processes only once).
    std::unique_ptr<Accumulator<size_t>> accumulator = replicaDist->createAccumulator<size_t>();
    for (size_t companionLoc = 0; companionLoc < numCompanionLocs; ++companionLoc)
      accumulator->addTerm(companionLoc, 1);
    size_t globalNumCompanionLocs = accumulator->computeResult();

    // Replace the original distribution with a PairOfDistributions, covering
    // both the original and companion locations.
    dist_ = std::make_shared<PairOfDistributions>(commMPI_, dist_, replicaDist,
                                                  numOriginalLocs,
                                                  upperBoundOnGlobalNumOriginalRecs);

    // Increment location counts on this processor. dim_info_ Location was already
    // updated above (before put_db); update the global/source counts here.
    obs_src_stats_.gNlocs += globalNumCompanionLocs;
    obs_src_stats_.sourceNlocs += globalNumCompanionLocs;
  }
}

// -----------------------------------------------------------------------------
void ObsSpace::createMissingObsErrors() {
  std::vector<float> obserror;  // Will be initialized only if necessary

  for (size_t i = 0; i < obsvars_.size(); ++i) {
    if (!has("ObsError", obsvars_[i])) {
      if (obserror.empty())
        obserror.assign(nlocs(), util::missingValue<float>());
      put_db("DerivedObsError", obsvars_[i], obserror, obsvars_.dimList());
    }
  }
}

// -----------------------------------------------------------------------------
void ObsSpace::appendMissingObsErrors(const std::size_t appendNlocs) {
  // First check if there are any of the simulated variables in the DerivedObsError
  // group. If so read in the variable and assign missing values to the locations
  // that were just appended.
  for (size_t ivar = 0; ivar < obsvars_.size(); ++ivar) {
    // Third argument to has() is skipDerived. If true don't look in the
    // given group name with "Derived" prepended to the name (in this case
    // don't look for "DerivedDerivedObsError").
    if (has("DerivedObsError", obsvars_[ivar], true)) {
      std::vector<float> obsError(nlocs());
      get_db("DerivedObsError", obsvars_[ivar], obsError);
      std::size_t indx = obsError.size() - appendNlocs;
      for (std::size_t iloc = 0; iloc < appendNlocs; ++iloc) {
        obsError[indx] = util::missingValue<float>();
        ++indx;
      }
      put_db("DerivedObsError", obsvars_[ivar], obsError, obsvars_.dimList());
    }
  }
}

// -----------------------------------------------------------------------------
void ObsSpace::generateLocationsToKeep(const CompareAction compareAction, const int threshold,
                                       const std::vector<int> & checkValues,
                                       std::vector<bool> & keepLocs) {
    // Form a boolean vector that shows which locations to keep from the specs for
    // the reduction (input args).
    keepLocs.resize(checkValues.size());
    if (compareAction == CompareAction::Equal) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] == threshold);
        }
    } else if (compareAction == CompareAction::NotEqual) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] != threshold);
        }
    } else if (compareAction == CompareAction::GreaterThan) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] > threshold);
        }
    } else if (compareAction == CompareAction::LessThan) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] < threshold);
        }
    } else if (compareAction == CompareAction::GreaterThanOrEqual) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] >= threshold);
        }
    } else if (compareAction == CompareAction::LessThanOrEqual) {
        for (std::size_t i = 0; i < checkValues.size(); ++i) {
            keepLocs[i] = (checkValues[i] <= threshold);
        }
    }
}

// -----------------------------------------------------------------------------
std::size_t ObsSpace::reduceVarDataValues(const std::vector<bool> & keepLocs) {
    // Walk through the variables in the obs_group_ container, and if a variable is
    // dimensioned by Location then perform the reduction. This is done by:
    //   1. read the variable data into a vector
    //   2. reduce in place in this vector (don't resize since the obs_group_ resize will
    //      do that step)
    //   3. write the vector back into the variable
    //
    //   Skip over the dimension variables
    //
    std::size_t numLocs = this->nlocs();
    std::size_t reducedNlocs = 0;
    Variable locVar = obs_group_->vars.open("Location");
    for (const auto & varName : obs_group_->listObjects<ObjectType::Variable>(true)) {
        Variable var = obs_group_->vars.open(varName);

        // skip if var is a dimension variable other than Location
        if (var.isDimensionScale() && (varName != "Location")) {
            continue;
        }

        // Process the variable if it is dimensioned by Location (which is always
        // the first dimension) or the variable is Location
        if (var.isDimensionScaleAttached(0, locVar) || (varName == "Location")) {
            std::vector<Dimensions_t> varShape = var.getDimensions().dimsCur;
            VarUtils::forAnySupportedVariableType(
                var,
                [&] (auto typeDiscriminator) {
                    typedef decltype(typeDiscriminator) T;
                    std::vector<T> varValues(numLocs);
                    var.read<T>(varValues);
                    reducedNlocs = reduceVarDataInPlace<T>(keepLocs, varShape, varValues);
                    var.write<T>(varValues);
                },
                VarUtils::ThrowIfVariableIsOfUnsupportedType(varName));
        }
    }

    // The adjusted number of locations is the count of true values in the keepLocs vector
    return reducedNlocs;
}

// -----------------------------------------------------------------------------
template <typename DataType>
std::size_t ObsSpace::reduceVarDataInPlace(const std::vector<bool> & keepLocs,
                                           const std::vector<Dimensions_t> & varShape,
                                           std::vector<DataType> & varValues,
                                           const bool doResize) {
    // The idea here is to walk through the vector while checking keepLocs and at the
    // same time keeping track of the next available index for moving the value to
    // the "left" when necessary.
    //
    // We need to handle multidimensioned variables which is what the varShape argument
    // is for. Since location is the first dimension, it will be the slowest varying
    // (row-major) and each location contains a contiguous block of memory to the
    // adjacent location. varShape can be used to figure out the size of these
    // contiguous blocks which will be the product of the sizes of the second
    // through N dimensions.
    const std::size_t blockSize = std::accumulate(varShape.begin() + 1, varShape.end(), 1,
                                                  std::multiplies<Dimensions_t>());
    std::size_t nextAvailable = 0;
    std::size_t iloc = 0;
    const std::size_t nlocs = varShape[0];
    while (iloc < nlocs) {
        // If keepLocs[iloc] is false, we will throw away varValues[iloc], so have
        // nextAvailable remain where it is. This is the next slot available for
        // the next location block we keep.
        if (keepLocs[iloc]) {
            // If nextAvailable == iloc, there is no need to move, but we still want
            // to advance nextAvailable to keep track of the next available slot
            if (iloc != nextAvailable) {
                const std::size_t locStart = iloc * blockSize;
                const std::size_t moveStart = nextAvailable * blockSize;
                for (size_t jloc = 0; jloc < blockSize; ++jloc) {
                    varValues[moveStart + jloc] = varValues[locStart + jloc];
                }
            }
            ++nextAvailable;
        }
        ++iloc;
    }

    // Note after exiting the loop above nextAvailable will be equal to the number
    // of locations kept
    if (doResize) {
        varValues.resize(nextAvailable);
    }
    return nextAvailable;
}

// -----------------------------------------------------------------------------
void ObsSpace::adjustDataMembersAfterReduce(const std::vector<bool> & keepLocs) {
    // Need to adjust data members related to locations and records according
    // to the locations that have been removed.

    // The data members obs_src_stats_ indices and recnums are both 1D vectors that
    // are "dimensioned" by Location, so it is convenient to use the keepLocs vector
    // and the reduceVarDataInPlace function to properly adjust their values. Note 4th
    // arguement of reduceVarDataInPlace when set to true tells that function to
    // resize the output vector.
    std::size_t reducedNlocs = reduceVarDataInPlace<std::size_t>(keepLocs,
        { static_cast<Dimensions_t>(obs_src_stats_.locIndices.size()) },
        obs_src_stats_.locIndices, true);
    reducedNlocs = reduceVarDataInPlace<std::size_t>(keepLocs,
        { static_cast<Dimensions_t>(obs_src_stats_.recNums.size()) },
        obs_src_stats_.recNums, true);

    // The adjusted obs_src_stats_ nrecs is the number of unique values in
    // obs_src_stats_ recNums (which has already been adjusted).
    std::set<std::size_t> uniqueRecNums;
    for (auto & recNum : obs_src_stats_.recNums) {
        uniqueRecNums.insert(recNum);
    }
    obs_src_stats_.nrecs = uniqueRecNums.size();

    // Update distribution
    dist_->reduce(keepLocs);

    // Rebuild the recidx_ data member using the newly adjusted
    // obs_src_stats_ indices and record nubmers data members.
    buildRecIdx();

    // Adjust obs_src_stats_ global nlocs, this is a sum across mpi tasks of the
    // adjusted nlocs (reducedNlocs) taking into account the obs distribution
    std::unique_ptr<Accumulator<size_t>> accumulator = dist_->createAccumulator<size_t>();
    for (size_t loc = 0; loc < reducedNlocs; ++loc) {
      accumulator->addTerm(loc, 1);
    }
    obs_src_stats_.gNlocs = accumulator->computeResult();
}

std::string ObsSpace::groupToUse(const std::string & group,
                                 const std::string & name,
                                 bool skipDerived) const {
    std::string groupToUse = "Derived" + group;
    if (skipDerived) {
        // In this case, we are not allowing the use of the "Derived" group,
        // so the only option is to use the given group name.
        groupToUse = group;
    } else {
        // In this case, we have the option to use the "Derived" group.
        // Prefer to use the "Derived" group if the variable exists in that group,
        // otherwise fall back to the given group name. The name parameter is coming
        // in with the channel suffix stripped off.
        if (use_dataframe_) {
            // OSDF container
            //
            // osdfColumnsFor resolves the variable onto the column(s) that hold it, so a
            // variable with a second (non-Location) dimension is recognized under its base
            // name even though the column names carry slice suffixes.
            //
            // This deliberately uses osdfColumnsFor rather than has(): has() reports every
            // variable as present when the ObsSpace is empty, which would make this pick a
            // "Derived" group whose columns do not exist.
            if (osdfColumnsFor(groupToUse, name).empty()) {
                groupToUse = group;
            }
        } else {
            // ObsGroup container
            // The ObsGroup exists function expects the channel suffix to be stripped off,
            // so it can do the check we want as is.
            if (!obs_group_->vars.exists(fullVarName(groupToUse, name)))
                groupToUse = group;
        }
    }
    return groupToUse;
}

// -----------------------------------------------------------------------------
const boost::optional<std::string> & ObsSpace::verticalCoordinate() const {
    return obs_params_->top_level_.verticalCoordinate.value();
}

// -----------------------------------------------------------------------------
}  // namespace ioda
