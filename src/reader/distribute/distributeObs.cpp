/*
 * (C) Copyright 2025 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#include "ioda/reader/distribute/distributeObs.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <numeric>
#include <string>
#include <unordered_set>
#include <variant>  // NOLINT(build/include_order): linter mis-identifies C++ header as C

#include "eckit/exception/Exceptions.h"
#include "eckit/mpi/Comm.h"
#include "ioda/containers/FrameCols.h"
#include "ioda/containers/FrameRows.h"
#include "ioda/containers/FrameUtils.h"
#include "ioda/containers/IFrame.h"
#include "ioda/containers/CreateIFrame.h"
#include "ioda/core/OsdfSchemaCheck.h"
#include "ioda/distribution/DistributionFactory.h"
#include "ioda/ioPool/ReaderPoolUtils.h"
#include "ioda/reader/distribute/osdfDistributeUtils.hpp"
#include "oops/mpi/mpi.h"
#include "oops/util/Logger.h"
#include "oops/util/Timer.h"

namespace ioda {
namespace reader {
namespace {  // anonymous namespace, so this overload can only be called via the public overloads
//---------------------------------------------------------------------
void distributeObs(const DistributionParametersBase & distParams,
                   const eckit::mpi::Comm & commAll,
                   const std::vector<std::string> & obsGroupVarList,
                   std::shared_ptr<Distribution> & inDist,
                   std::unique_ptr<osdf::IFrame> & inOsdf,
                   std::shared_ptr<Distribution> & outDist,
                   std::unique_ptr<osdf::IFrame> & outOsdf,
                   std::vector<std::size_t> & outRecNums,
                   const std::size_t maxBatchSize,
                   const bool preserveInputs) {
  oops::Log::trace() << "reader::distributeObs start" << std::endl;
  util::Timer timer("ioda::reader", "distributeObs");

  if (!preserveInputs) {
    // In this mode the code is assuming inputs and outputs are the same objects.
    ASSERT_MSG(&inDist == &outDist, "distributeObs: Input and output distributions must "
      "be the same in this mode");
    ASSERT_MSG(&inOsdf == &outOsdf, "distributeObs: Input and output OSDF containers must "
      "be the same in this mode");
  }

  // The column loops below run collective MPI operations (one per column or batch of
  // columns), so every MPI task must hold the same columns in the same order with the same types.
  osdfCheckSchemaAcrossRanks(*inOsdf, commAll, "distributeObs");

  // The batches of columns are formed from maxBatchSize, so every MPI task must have the same
  // value. If they did not, the tasks would not make the same exchanges and would stall each
  // other, so stop with a message instead. The result is the same on every task, so they all
  // stop together.
  std::size_t smallestMaxBatchSize = 0;
  std::size_t largestMaxBatchSize = 0;
  commAll.allReduce(maxBatchSize, smallestMaxBatchSize, eckit::mpi::min());
  commAll.allReduce(maxBatchSize, largestMaxBatchSize, eckit::mpi::max());
  std::string msg
    = "distributeObs: max batch size must be the same on all MPI tasks, but it ranges from "
      + std::to_string(smallestMaxBatchSize) + " to " + std::to_string(largestMaxBatchSize);
  ASSERT_MSG(smallestMaxBatchSize == largestMaxBatchSize, msg);
  // tempDistOut is the user-requested new distribution type (Step 4 of design, (now moved to top))
  std::shared_ptr<Distribution> tempDistOut = DistributionFactory::create(commAll, distParams);

  // Deal with the special case of input containers that hold no columns on any rank (e.g. when
  // every input file was missing and skipped), and we don't need to create a new osdf to
  // return. Nothing to distribute. Containers that hold columns but no rows go through the
  // steps below, so that the output has the same column order as when there are rows.
  //
  // Note we have verified that all the ranks have the same columns above, so this condition
  // has the same value on every rank.
  if (!preserveInputs && inOsdf->numCols() == 0) {
    outRecNums.resize(0);
    outDist = tempDistOut;
    tempDistOut.reset();
    return;
  }

  // Deal with the special case of when user requests the IdentityDistribution.
  if (distParams.name.value() == "Identity") {
    // Note that we do not allow preserveInputs=true in the Identity distribution case,
    // so the in/out references are definitely the same inside this conditional block.
    ASSERT_MSG(&inDist == &outDist, "distributeObs: Input and output distributions must be "
      "the same for Identity distribution");
    ASSERT_MSG(&inOsdf == &outOsdf, "distributeObs: Input and output OSDF containers must be "
      "the same for Identity distribution");
    if (!obsGroupVarList.empty()) {
      oops::Log::warning() <<
        "WARNING: an ObsSpace configured to group locations into records is using the "
        "Identity distribution, which keeps each location on the MPI process on which it has "
        "been placed by the reader. This will produce incorrect results (with records split across "
        "multiple MPI processes) unless the reader is configured to ensure locations belonging to "
        "the same record are kept together. This can be done only for the ODB reader. If you are "
        "using any other reader, switch to a different distribution (e.g. RoundRobin); if you're "
        "using the ODB reader, make sure the 'record grouping columns' option in the query file is "
        "set correctly (see "
        "https://jointcenterforsatellitedataassimilation-jedi-docs.readthedocs-hosted.com/en/"
        "latest/inside/jedi-components/ioda/file-formats.html#reading-odb-files-in-parallel "
        "for more information)." << std::endl;
    }
    tempDistOut->setNumberLocations(inOsdf->numRows());

    // Group locations stored on this MPI process into records. Assign a (local) record index to
    // each location.
    std::vector<std::size_t> recNums;
    osdfAssignRecordNumbers(*inOsdf, obsGroupVarList, recNums);
    // Records are numbered consecutively, so the number of records on this process is simply the
    // highest record index plus one.
    const std::size_t numRecords =
      recNums.empty() ? 0 : (*std::max_element(recNums.begin(), recNums.end()) + 1);
    // Make record indices on different MPI processes unique by offsetting them by the total number
    // of records stored on MPI processes with lower ranks.
    std::size_t recNumOffset = numRecords;
    oops::mpi::exclusiveScan(commAll, recNumOffset);
    std::transform(recNums.begin(), recNums.end(), recNums.begin(),
                   [recNumOffset] (std::size_t recNum) { return recNum + recNumOffset; });

    outRecNums = std::move(recNums);
    outDist = tempDistOut;
    tempDistOut.reset();
    return;
  }

  // standard distribution logic starts here
  std::unique_ptr<osdf::IFrame> globalOsdf = std::make_unique<osdf::FrameCols>();

  // The distribution passed in via inDist is used to allGatherv the columns needed to compute
  // the new distribution, and the source tags. (Step 1.)
  ASSERT_MSG(inDist, "distributeObs: distribution object passed in via inDist is nullptr.");

  // Record the number of rows this rank holds before any columns are removed from inOsdf.
  const std::size_t numLocalRows = inOsdf->numRows();

  // allGather just the variables needed for record grouping and MPI distribution to the globalOsdf
  // (Step 2.)
  // Global lat/lon are always needed in order to call applyMpiDistribution
  const std::string latColName = "MetaData/latitude";
  const std::string lonColName = "MetaData/longitude";
  std::unordered_set<std::string> computeColumns = {latColName, lonColName};
  for (const auto & colName : obsGroupVarList) {
    computeColumns.insert("MetaData/" + colName);
  }

  // allGather the computation required columns. If preserveInputs=false, these columns also get
  // removed from inOsdf.
  for (const auto & colName : computeColumns) {
    ASSERT_MSG(inOsdf->hasColumn(colName),
               "distributeObs: required column " + colName + " is missing from input osdf.");
    osdf::FrameUtils::callWithSupportedType(
      inOsdf->getColumnType(colName),
      [&](auto typeDiscriminator) {
        using T = decltype(typeDiscriminator);
        std::vector<T> values;
        std::string unit = inOsdf->getColumnUnits(colName);
        inOsdf->getColumn(colName, values);
        inDist->allGatherv(values);
        globalOsdf->appendNewColumn(colName, values, unit);
        if (!preserveInputs) {
          inOsdf->removeColumn(colName);
        }
      });
  }

  // Gather a source tag for every row through the same inDist->allGatherv as the columns
  // above. Whatever order (and subset of rows) the input distribution gathers, each gathered
  // tag names the rank and local row that hold that global row. These are used below to build
  // the plan that sends each rank only the rows it selected.
  std::vector<std::int64_t> globalSourceTags = makeSourceTags(commAll.rank(), numLocalRows);
  inDist->allGatherv(globalSourceTags);

  // Assign the record number for each location in the globalOsdf (Step 3.)
  std::vector<std::size_t> globalRecNums;
  osdfAssignRecordNumbers(*globalOsdf, obsGroupVarList, globalRecNums);

  // (Step 4 of the design doc has been moved to the top of this function)

  // Apply the MPI distribution to determine which locations/records
  // belong to this MPI process (Step 5.)
  std::vector<float> lonValues, latValues;
  globalOsdf->getColumn(lonColName, lonValues);
  globalOsdf->getColumn(latColName, latValues);
  size_t globalNlocs = latValues.size();
  ASSERT(globalNlocs == globalRecNums.size());
  std::vector<std::size_t> globalLocIndices(globalNlocs);
  // applyMpiDistribution was designed for use outside the Load/Filter/Distribute paradigm. The
  // globalLocIndices we pass it here are just 0 to N-1, the row positions in globalOsdf, which
  // are used below to select this rank's rows. The locations' positions in the input files are
  // held in the sourceLocationIndices column, which moves with the rows.
  std::iota(globalLocIndices.begin(), globalLocIndices.end(), 0);
  std::vector<std::size_t> localLocIndices, localRecNums;
  std::size_t localNlocs, localNrecs;

  ioda::IoPool::applyMpiDistribution(tempDistOut, false,
                                    lonValues, latValues,
                                    globalLocIndices,
                                    globalRecNums,
                                    localLocIndices,
                                    localRecNums,
                                    localNlocs,
                                    localNrecs);

  // Make the locations of each record contiguous on this rank. The locations come out of
  // applyMpiDistribution in the order of the gathered rows, where a record's locations can
  // be interleaved with those of other records. This is only needed when obs grouping is
  // in use (otherwise each location is its own record and the order is already contiguous),
  // and only for non-overlapping distributions, since with overlapping distributions (Halo)
  // it doesn't make sense to do obs grouping.
  if (!obsGroupVarList.empty() && tempDistOut->isNonoverlapping()) {
    makeRecordsContiguous(localLocIndices, localRecNums);
  }

  // Build the plan for moving the rows of the remaining columns: which of this rank's rows go
  // to which ranks, and where the rows this rank receives belong in its output.
  ASSERT(globalSourceTags.size() == globalNlocs);
  const RowExchangePlan plan =
    buildRowExchangePlan(commAll, globalSourceTags, localLocIndices, numLocalRows);
  globalSourceTags = {};

  // Create the rank-specific osdf container to hold only this rank's locations (Step 6.)
  std::unique_ptr<osdf::IFrame> tempRankOsdf = osdf::createIFrame(inOsdf->frameType());

  // For the global columns already in memory, select the rows from the globalOsdf that
  // correspond to this rank's locations, then remove each global column after it has been
  // processed. (Step 7.)
  for (const auto & colName : computeColumns) {
    osdfSelectRankData(globalOsdf, tempRankOsdf, colName, localLocIndices);
    globalOsdf->removeColumn(colName);
  }

  // (Step 8.) Move remaining columns from inOsdf to ranks that selected their rows, and add them
  // to tempRankOsdf.
  // Each rank sends only the rows other ranks selected, and receives only its own rows.
  // Due to the way removeColumn() is implemented, it is faster to remove columns from
  // inOutOsdf walking backwards through the column list.
  //
  // Columns are sent in batches of the same type, with a fixed number
  // of columns and at most maxBatchSize entries per batch.
  // The largest number of rows any rank moves (plan.maxExchangeRows) dictates the number of
  // columns in a batch.
  // One batch is sent per MPI exchange, with all ranks participating and synced by MPI barriers
  // A rank sends an empty batch when it has no more data to send.
  const std::vector<std::string> inColNames = inOsdf->columnNames();
  std::vector<std::string> exchangeNames;
  for (auto it = inColNames.rbegin(); it != inColNames.rend(); ++it) {
    if (preserveInputs && computeColumns.find(*it) != computeColumns.end()) {
      // This column was already processed earlier, but wasn't removed, so skip it
      continue;
    }
    exchangeNames.push_back(*it);
  }

  // Positions in exchangeNames of the columns of each type, with the types in order of first use.
  std::vector<osdf::consts::eDataTypes> typeOrder;
  std::map<osdf::consts::eDataTypes, std::vector<std::size_t>> positionsByType;
  for (std::size_t i = 0; i < exchangeNames.size(); ++i) {
    const osdf::consts::eDataTypes dtype = inOsdf->getColumnType(exchangeNames[i]);
    if (positionsByType.find(dtype) == positionsByType.end()) typeOrder.push_back(dtype);
    positionsByType[dtype].push_back(i);
  }

  using ColumnValues = std::variant<std::vector<int>, std::vector<std::int64_t>,
                                    std::vector<float>, std::vector<char>,
                                    std::vector<std::string>>;
  struct MovedColumn {
    std::string unit;
    ColumnValues values;
  };
  std::vector<MovedColumn> moved(exchangeNames.size());

  const std::size_t columnsPerBatch = plan.columnsPerBatch(maxBatchSize);
  for (const osdf::consts::eDataTypes dtype : typeOrder) {
    const std::vector<std::size_t> &positions = positionsByType[dtype];
    // Could also use columnsPerBatch for eString,
    // but have no control of column size in memory.
    // Buffer would be very large.
    const std::size_t numColumnsToTransfer = (dtype == osdf::consts::eString) ? 1 : columnsPerBatch;

    for (std::size_t first = 0; first < positions.size(); first += numColumnsToTransfer) {
      const std::size_t last = std::min(first + numColumnsToTransfer, positions.size());
      osdf::FrameUtils::callWithSupportedType(dtype, [&](auto typeDiscriminator) {
        using T = decltype(typeDiscriminator);
        std::vector<std::vector<T>> values(last - first);
        for (std::size_t j = 0; j < values.size(); ++j) {
          const std::string &colName       = exchangeNames[positions[first + j]];
          moved[positions[first + j]].unit = inOsdf->getColumnUnits(colName);
          inOsdf->getColumn(colName, values[j]);
          if (!preserveInputs) {
            inOsdf->removeColumn(colName);
          }
        }
        std::vector<std::vector<T>> batchValues;
        exchangeColumns(commAll, plan, values, batchValues);
        values = {};
        for (std::size_t j = 0; j < batchValues.size(); ++j) {
          moved[positions[first + j]].values = std::move(batchValues[j]);
        }
      });
      // Keep every rank in step after each batch, i.e. prevent sending tasks from
      // running ahead of receiving tasks and flooding low level resource.
      // Alltoallv does not guarantee this as it typically uses non-blocking transfers.
      commAll.barrier();
    }
  }

  for (std::size_t i = 0; i < exchangeNames.size(); ++i) {
    std::visit([&](auto & columnValues) {
                 tempRankOsdf->appendNewColumn(exchangeNames[i], columnValues, moved[i].unit);
                 columnValues = {};
               },
               moved[i].values);
  }

  outDist = tempDistOut;
  tempDistOut.reset();

  // Update the outOsdf to be the rank-specific osdf (Step 9.)
  outOsdf = std::move(tempRankOsdf);

  outRecNums = std::move(localRecNums);

  oops::Log::trace() << "reader::distributeObs end" << std::endl;
}
}  // anonymous namespace

void distributeObs(const DistributionParametersBase & distParams,
                   const eckit::mpi::Comm & commAll,
                   const std::vector<std::string> & obsGroupVarList,
                   std::shared_ptr<Distribution> & inOutDist,
                   std::unique_ptr<osdf::IFrame> & inOutOsdf,
                   std::vector<std::size_t> & outRecNums,
                   const std::size_t maxBatchSize) {
  distributeObs(distParams, commAll, obsGroupVarList, inOutDist, inOutOsdf,
                inOutDist, inOutOsdf, outRecNums, maxBatchSize, false);
}

void distributeObs(const DistributionParametersBase & distParams,
                   const eckit::mpi::Comm & commAll,
                   const std::vector<std::string> & obsGroupVarList,
                   std::shared_ptr<Distribution> & inDist,
                   std::unique_ptr<osdf::IFrame> & inOsdf,
                   std::shared_ptr<Distribution> & outDist,
                   std::unique_ptr<osdf::IFrame> & outOsdf,
                   std::vector<std::size_t> & outRecNums,
                   const std::size_t maxBatchSize) {
  // Disallow this overload for the Identity distribution since it does not make sense and would
  // waste memory.
  ASSERT_MSG(distParams.name.value() != "Identity",
    "The distributeObs overload with separate input and output variables does not allow the "
    "Identity distribution");
  // If caller is passing both input and output variables, then they must be different variables.
  ASSERT_MSG(&inDist != &outDist, "distributeObs: Input and output distributions cannot "
    "be the same in this mode");
  ASSERT_MSG(&inOsdf != &outOsdf, "distributeObs: Input and output OSDF containers cannot "
    "be the same in this mode");

  distributeObs(distParams, commAll, obsGroupVarList, inDist, inOsdf,
                outDist, outOsdf, outRecNums, maxBatchSize, true);
}

}  // namespace reader
}  // namespace ioda
