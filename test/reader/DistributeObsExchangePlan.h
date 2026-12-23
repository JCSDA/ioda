/*
 * (C) Copyright 2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <numeric>
#include <set>
#include <string>
#include <vector>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "eckit/config/LocalConfiguration.h"
#include "eckit/mpi/Comm.h"
#include "eckit/testing/Test.h"

#include "ioda/containers/CreateIFrame.h"
#include "ioda/containers/FrameCols.h"
#include "ioda/containers/FrameRows.h"
#include "ioda/containers/FrameUtils.h"
#include "ioda/containers/IFrame.h"
#include "ioda/distribution/Distribution.h"
#include "ioda/distribution/DistributionFactory.h"
#include "ioda/distribution/IdentityDistribution.h"
#include "ioda/ioPool/IoPoolParameters.h"
#include "ioda/ioPool/ReaderPoolUtils.h"
#include "ioda/reader/distribute/distributeObs.hpp"
#include "ioda/reader/distribute/osdfDistributeUtils.hpp"
#include "ioda/test/reader/MpiFailureCounter.h"
#include "ioda/test/reader/RankHoldings.h"

#include "oops/mpi/mpi.h"
#include "oops/runs/Test.h"

// Tests of reader::distributeObs over a range of inputs, input distributions and target
// distributions, on whatever number of MPI tasks the test runs on.
//
// Each case checks the output of distributeObs two ways:
//  1. Against a reference made with the previous method of moving the data: gather every column
//     to every rank through the input distribution, then pick out this rank's rows. The rows are
//     selected with the same functions distributeObs uses (applyMpiDistribution,
//     makeRecordsContiguous), so this checks that the rows are moved correctly and that the
//     output is identical to the previous method's.
//  2. Against properties that don't depend on distributeObs's own code: every output row's
//     columns come from one input row, non-overlapping distributions hold every input row once,
//     and with obs grouping each record is whole on one rank and in contiguous rows.

namespace ioda {
namespace test {
namespace distributeobsexchangeplan {

// -----------------------------------------------------------------------------
// Input data
// -----------------------------------------------------------------------------

// Row ids are numbered across ranks in rank order: this rank's rows, and every rank's.
inline std::vector<int> localRowIds(const Holdings holdings, const int rank) {
  std::size_t first = 0;
  for (int r = 0; r < rank; ++r) first += numRowsHeld(holdings, r);
  std::vector<int> ids(numRowsHeld(holdings, rank));
  std::iota(ids.begin(), ids.end(), static_cast<int>(first));
  return ids;
}

inline std::size_t totalRows(const Holdings holdings, const int size) {
  std::size_t total = 0;
  for (int r = 0; r < size; ++r) total += numRowsHeld(holdings, r);
  return total;
}

// Column values, each a function of the row id, so that any rank can check any row.
// Station ids come in pairs of rows, (id / 2) % 7, so records are interleaved with each other
// in the input order and many of them are split across the ranks that hold the rows.
const char * const kIdColumn = "sourceLocationIndices";
const char * const kStationColumn = "MetaData/stationIdentification";
const std::vector<std::string> kGroupingVars = {"stationIdentification"};

inline float latitudeOf(const int id) { return static_cast<float>((id * 7) % 11 - 5); }
inline float longitudeOf(const int id) { return static_cast<float>((id * 37) % 360); }
inline std::string stationOf(const int id) { return "sta" + std::to_string((id / 2) % 7); }
inline std::int64_t dateTimeOf(const int id) { return 1782950400 + 60 * std::int64_t{id}; }
inline float obsValueOf(const int id) { return 200.0f + 0.5f * static_cast<float>(id); }
inline int qcOf(const int id) { return (id * 3) % 17; }
inline int countOf(const int id) { return (id * 5) % 13; }
inline char flagOf(const int id) { return static_cast<char>('a' + id % 26); }
// Strings of varying length, including empty ones.
inline std::string commentOf(const int id) {
  if (id % 4 == 0) return "";
  return "c" + std::to_string(id) + std::string(id % 3, 'z');
}

// A frame holding the rows with the given ids, with at least one column of each OSDF column
// type. There are three int columns, so that moving them in batches of two leaves a shorter
// last batch.
inline std::unique_ptr<osdf::IFrame> makeFrame(const std::string & frameType,
                                               const std::vector<int> & ids) {
  std::unique_ptr<osdf::IFrame> frame = osdf::createIFrame(frameType);
  std::vector<float> lat, lon, obsValue;
  std::vector<std::string> station, comment;
  std::vector<std::int64_t> dateTime;
  std::vector<int> qc, count;
  std::vector<char> flag;
  for (const int id : ids) {
    lat.push_back(latitudeOf(id));
    lon.push_back(longitudeOf(id));
    station.push_back(stationOf(id));
    dateTime.push_back(dateTimeOf(id));
    obsValue.push_back(obsValueOf(id));
    qc.push_back(qcOf(id));
    count.push_back(countOf(id));
    flag.push_back(flagOf(id));
    comment.push_back(commentOf(id));
  }
  frame->appendNewColumn(kIdColumn, ids, "");
  frame->appendNewColumn("MetaData/latitude", lat, "degrees_north");
  frame->appendNewColumn("MetaData/longitude", lon, "degrees_east");
  frame->appendNewColumn(kStationColumn, station, "");
  frame->appendNewColumn("MetaData/dateTime", dateTime, "seconds since 1970-01-01T00:00:00Z");
  frame->appendNewColumn("ObsValue/brightnessTemperature", obsValue, "K");
  frame->appendNewColumn("PreQC/brightnessTemperature", qc, "");
  frame->appendNewColumn("DiagnosticFlags/flag", flag, "");
  frame->appendNewColumn("MetaData/comment", comment, "");
  frame->appendNewColumn("DiagnosticFlags/count", count, "");
  return frame;
}

inline std::vector<int> rowIds(const osdf::IFrame & frame) {
  std::vector<int> ids;
  if (frame.numRows() > 0) frame.getColumn(kIdColumn, ids);
  return ids;
}

// -----------------------------------------------------------------------------
// Distributions
// -----------------------------------------------------------------------------

// Parameters for a target distribution. Halo uses its default centres, spread evenly along the
// equator, with a radius small enough that neighbouring halos overlap (and, on few ranks, some
// rows are in no halo at all).
inline std::unique_ptr<DistributionParametersBase> makeDistParams(
    const std::string & distName, const std::vector<int> & selectedRanks = {}) {
  eckit::LocalConfiguration conf;
  conf.set("name", distName);
  if (distName == "Halo") {
    conf.set("radius", 6.0e6);
    conf.set("halo size", 0.0);
  }
  if (distName == "SelectedRanks") {
    conf.set("ranks", selectedRanks);
  }
  std::unique_ptr<DistributionParametersBase> params =
      DistributionFactory::createParameters(distName);
  params->validateAndDeserialize(conf);
  return params;
}

// The ranks the writer collects onto: rank 0, and the last rank when there is more than one.
inline std::vector<int> writerRanks(const int size) {
  return size > 1 ? std::vector<int>{0, size - 1} : std::vector<int>{0};
}

inline std::shared_ptr<Distribution> makeIdentity(const eckit::mpi::Comm & comm,
                                                  const std::size_t numRows) {
  std::shared_ptr<Distribution> dist =
      std::make_shared<IdentityDistribution>(comm, IdentityDistribution::Parameters_{});
  dist->setNumberLocations(numRows);
  return dist;
}

// -----------------------------------------------------------------------------
// Reference: the previous method of moving the rows
// -----------------------------------------------------------------------------

inline std::unique_ptr<osdf::IFrame> referenceDistribute(
    const DistributionParametersBase & params, const eckit::mpi::Comm & comm,
    const std::vector<std::string> & groupVars, const Distribution & inDist,
    const osdf::IFrame & in, std::vector<std::size_t> & refRecNums) {
  std::shared_ptr<Distribution> dist = DistributionFactory::create(comm, params);

  // Gather the columns that decide the distribution, as distributeObs does.
  std::vector<float> lat, lon;
  in.getColumn("MetaData/latitude", lat);
  in.getColumn("MetaData/longitude", lon);
  inDist.allGatherv(lat);
  inDist.allGatherv(lon);
  osdf::FrameCols globalCompute;
  globalCompute.appendNewColumn("MetaData/latitude", lat);
  globalCompute.appendNewColumn("MetaData/longitude", lon);
  for (const std::string & var : groupVars) {
    std::vector<std::string> values;
    in.getColumn("MetaData/" + var, values);
    inDist.allGatherv(values);
    globalCompute.appendNewColumn("MetaData/" + var, values);
  }
  std::vector<std::size_t> globalRecNums;
  reader::osdfAssignRecordNumbers(globalCompute, groupVars, globalRecNums);

  std::vector<std::size_t> globalLocIndices(lat.size());
  std::iota(globalLocIndices.begin(), globalLocIndices.end(), 0);
  std::vector<std::size_t> localLocIndices;
  std::size_t localNlocs, localNrecs;
  IoPool::applyMpiDistribution(dist, false, lon, lat, globalLocIndices, globalRecNums,
                               localLocIndices, refRecNums, localNlocs, localNrecs);
  if (!groupVars.empty() && dist->isNonoverlapping()) {
    reader::makeRecordsContiguous(localLocIndices, refRecNums);
  }

  // Gather every column to every rank and keep this rank's rows.
  std::unique_ptr<osdf::IFrame> out = osdf::createIFrame(in.frameType());
  for (const std::string & colName : in.columnNames()) {
    osdf::FrameUtils::callWithSupportedType(
      in.getColumnType(colName),
      [&](auto typeDiscriminator) {
        using T = decltype(typeDiscriminator);
        std::vector<T> values;
        in.getColumn(colName, values);
        inDist.allGatherv(values);
        std::vector<T> selected;
        for (const std::size_t row : localLocIndices) selected.push_back(values[row]);
        out->appendNewColumn(colName, selected, in.getColumnUnits(colName));
      });
  }
  return out;
}

// -----------------------------------------------------------------------------
// Checks (local: they make no collective calls)
// -----------------------------------------------------------------------------

// Same columns (by name: the order of columns is not part of the result), types, units and
// values, row by row.
inline void compareFrames(const osdf::IFrame & test, const osdf::IFrame & ref,
                          const std::string & context, FailureCounter & failures) {
  std::vector<std::string> testNames = test.columnNames();
  std::vector<std::string> refNames = ref.columnNames();
  std::sort(testNames.begin(), testNames.end());
  std::sort(refNames.begin(), refNames.end());
  failures.check(testNames == refNames, context, "column names differ");
  failures.check(test.numRows() == ref.numRows(), context,
                 "rows: " + std::to_string(test.numRows()) + " expected " +
                 std::to_string(ref.numRows()));
  if (testNames != refNames || test.numRows() != ref.numRows()) return;
  if (ref.numRows() == 0) return;
  for (const std::string & colName : refNames) {
    failures.check(test.getColumnType(colName) == ref.getColumnType(colName), context,
                   "type of " + colName);
    failures.check(test.getColumnUnits(colName) == ref.getColumnUnits(colName), context,
                   "units of " + colName);
    if (test.getColumnType(colName) != ref.getColumnType(colName)) continue;
    osdf::FrameUtils::callWithSupportedType(
      ref.getColumnType(colName),
      [&](auto typeDiscriminator) {
        using T = decltype(typeDiscriminator);
        std::vector<T> testValues, refValues;
        test.getColumn(colName, testValues);
        ref.getColumn(colName, refValues);
        failures.check(testValues == refValues, context, "values of " + colName);
      });
  }
}

// Every column of every row holds the value for that row's id: no column has been moved out of
// step with the others.
inline void checkRowsConsistent(const osdf::IFrame & frame, const std::string & context,
                                FailureCounter & failures) {
  const std::unique_ptr<osdf::IFrame> expected = makeFrame(frame.frameType(), rowIds(frame));
  compareFrames(frame, *expected, context + " (row consistency)", failures);
}

// With obs grouping, each record's rows are contiguous on this rank.
inline void checkRecordsContiguous(const osdf::IFrame & frame, const std::string & context,
                                   FailureCounter & failures) {
  if (frame.numRows() == 0) return;
  std::vector<std::string> stations;
  frame.getColumn(kStationColumn, stations);
  std::set<std::string> finished;
  for (std::size_t i = 1; i < stations.size(); ++i) {
    if (stations[i] != stations[i - 1]) {
      finished.insert(stations[i - 1]);
      failures.check(finished.count(stations[i]) == 0, context,
                     "record " + stations[i] + " is not in contiguous rows");
    }
  }
}

// -----------------------------------------------------------------------------
// Checks across ranks (collective)
// -----------------------------------------------------------------------------

// Non-overlapping distributions hold each row on one rank only. With expectAll, every row in
// allIds must be held somewhere.
inline void checkEachRowOnce(const eckit::mpi::Comm & comm, const osdf::IFrame & frame,
                             const std::vector<int> & allIds, const bool expectAll,
                             const std::string & context, FailureCounter & failures) {
  std::vector<int> ids = rowIds(frame);
  oops::mpi::allGatherv(comm, ids);
  std::sort(ids.begin(), ids.end());
  failures.check(std::adjacent_find(ids.begin(), ids.end()) == ids.end(), context,
                 "a row is held on more than one rank");
  if (expectAll) {
    failures.check(ids == allIds, context, "rows held do not match the input rows");
  }
}

// With obs grouping, each record is held whole on one rank.
inline void checkRecordsOnOneRank(const eckit::mpi::Comm & comm, const osdf::IFrame & frame,
                                  const std::string & context, FailureCounter & failures) {
  std::vector<std::string> stations;
  if (frame.numRows() > 0) frame.getColumn(kStationColumn, stations);
  const std::set<std::string> local(stations.begin(), stations.end());
  std::vector<std::string> gathered(local.begin(), local.end());
  oops::mpi::allGatherv(comm, gathered);
  std::sort(gathered.begin(), gathered.end());
  failures.check(std::adjacent_find(gathered.begin(), gathered.end()) == gathered.end(),
                 context, "a record is split across ranks");
}

// -----------------------------------------------------------------------------
// Cases
// -----------------------------------------------------------------------------

// Reader path: rows start where the io pool read them (Identity input distribution) and are
// moved to the target distribution. Both distributeObs overloads are checked.
inline void checkReaderCase(const std::string & frameType, const Holdings holdings,
                            const std::string & targetName, const bool grouping,
                            const std::size_t maxBatchSize,
                            FailureCounter & failures) {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  const std::string context = "reader, " + frameType + ", holdings " + name(holdings) +
      ", target " + targetName + (grouping ? ", grouping" : "") + ", max batch size " +
      std::to_string(maxBatchSize);
  const std::vector<int> ids = localRowIds(holdings, comm.rank());
  const std::unique_ptr<DistributionParametersBase> params =
      makeDistParams(targetName, writerRanks(comm.size()));
  const std::vector<std::string> groupVars =
      grouping ? kGroupingVars : std::vector<std::string>{};

  // Reference.
  std::unique_ptr<osdf::IFrame> in = makeFrame(frameType, ids);
  std::shared_ptr<Distribution> inDist = makeIdentity(comm, in->numRows());
  std::vector<std::size_t> refRecNums;
  const std::unique_ptr<osdf::IFrame> ref =
      referenceDistribute(*params, comm, groupVars, *inDist, *in, refRecNums);

  // Overload that preserves its inputs.
  std::shared_ptr<Distribution> outDist;
  std::unique_ptr<osdf::IFrame> out = osdf::createIFrame(frameType);
  std::vector<std::size_t> outRecNums;
  reader::distributeObs(*params, comm, groupVars, inDist, in, outDist, out, outRecNums,
                        maxBatchSize);
  compareFrames(*out, *ref, context + ", preserve inputs", failures);
  failures.check(outRecNums == refRecNums, context + ", preserve inputs", "record numbers");
  failures.check(outDist && outDist->name() == targetName, context, "output distribution");
  compareFrames(*in, *makeFrame(frameType, ids), context + ", input after preserve inputs",
                failures);
  failures.check(inDist->name() == "Identity", context, "input distribution was replaced");

  // Overload that replaces its inputs.
  std::unique_ptr<osdf::IFrame> inOut = makeFrame(frameType, ids);
  std::shared_ptr<Distribution> inOutDist = makeIdentity(comm, inOut->numRows());
  std::vector<std::size_t> inOutRecNums;
  reader::distributeObs(*params, comm, groupVars, inOutDist, inOut, inOutRecNums,
                        maxBatchSize);
  compareFrames(*inOut, *ref, context + ", replace inputs", failures);
  failures.check(inOutRecNums == refRecNums, context + ", replace inputs", "record numbers");

  // Properties.
  checkRowsConsistent(*out, context, failures);
  if (outDist->isNonoverlapping()) {
    std::vector<int> allIds(totalRows(holdings, comm.size()));
    std::iota(allIds.begin(), allIds.end(), 0);
    checkEachRowOnce(comm, *out, allIds, true, context, failures);
    if (grouping) {
      checkRecordsContiguous(*out, context, failures);
      checkRecordsOnOneRank(comm, *out, context, failures);
    }
  }
}

// Writer path: rows are first distributed as an ObsSpace holds them (firstTarget), and then
// collected onto the writer ranks with SelectedRanks, using the ObsSpace's distribution as the
// input distribution, as collectObs does.
inline void checkWriterCase(const std::string & frameType, const Holdings holdings,
                            const std::string & firstTarget,
                            const std::size_t maxBatchSize,
                            FailureCounter & failures) {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  const std::string context = "writer, " + frameType + ", holdings " + name(holdings) +
      ", from " + firstTarget + ", max batch size " + std::to_string(maxBatchSize);
  const std::vector<int> ids = localRowIds(holdings, comm.rank());
  const std::unique_ptr<DistributionParametersBase> firstParams = makeDistParams(firstTarget);
  const std::unique_ptr<DistributionParametersBase> writerParams =
      makeDistParams("SelectedRanks", writerRanks(comm.size()));

  // The obs space's rows and distribution. Made twice, for the two overloads below.
  auto makeObsSpaceRows = [&](std::shared_ptr<Distribution> & dist,
                              std::unique_ptr<osdf::IFrame> & frame) {
    frame = makeFrame(frameType, ids);
    dist = makeIdentity(comm, frame->numRows());
    std::vector<std::size_t> recNums;
    reader::distributeObs(*firstParams, comm, {}, dist, frame, recNums,
                          IoPool::kDefaultMaxBatchSize);
    dist->computePatchLocs();
  };
  std::shared_ptr<Distribution> inDist, inDistCopy;
  std::unique_ptr<osdf::IFrame> in, inCopy;
  makeObsSpaceRows(inDist, in);
  makeObsSpaceRows(inDistCopy, inCopy);

  // Reference.
  std::vector<std::size_t> refRecNums;
  const std::unique_ptr<osdf::IFrame> ref =
      referenceDistribute(*writerParams, comm, kGroupingVars, *inDist, *in, refRecNums);

  // Overload that preserves its inputs.
  std::shared_ptr<Distribution> outDist;
  std::unique_ptr<osdf::IFrame> out = osdf::createIFrame(frameType);
  std::vector<std::size_t> outRecNums;
  reader::distributeObs(*writerParams, comm, kGroupingVars, inDist, in, outDist, out,
                        outRecNums, maxBatchSize);
  compareFrames(*out, *ref, context + ", preserve inputs", failures);
  failures.check(outRecNums == refRecNums, context + ", preserve inputs", "record numbers");
  compareFrames(*in, *inCopy, context + ", input after preserve inputs", failures);

  // Overload that replaces its inputs.
  std::vector<std::size_t> inOutRecNums;
  reader::distributeObs(*writerParams, comm, kGroupingVars, inDistCopy, inCopy, inOutRecNums,
                        maxBatchSize);
  compareFrames(*inCopy, *ref, context + ", replace inputs", failures);
  failures.check(inOutRecNums == refRecNums, context + ", replace inputs", "record numbers");

  // Properties. Only the writer ranks hold rows. Rows reach the writer once each, and when the
  // obs space held every row (all but Halo, which can leave rows outside every halo), all of
  // them.
  const std::vector<int> ranks = writerRanks(comm.size());
  if (std::find(ranks.begin(), ranks.end(), comm.rank()) == ranks.end()) {
    failures.check(out->numRows() == 0, context, "a rank that is not a writer holds rows");
  }
  checkRowsConsistent(*out, context, failures);
  std::vector<int> allIds(totalRows(holdings, comm.size()));
  std::iota(allIds.begin(), allIds.end(), 0);
  checkEachRowOnce(comm, *out, allIds, firstTarget != "Halo", context, failures);
  checkRecordsContiguous(*out, context, failures);
  checkRecordsOnOneRank(comm, *out, context, failures);
}

inline const std::vector<std::string> & frameTypes() {
  static const std::vector<std::string> types = {"FrameRows", "FrameCols"};
  return types;
}

inline void testReaderPath() {
  FailureCounter failures;
  for (const std::string & frameType : frameTypes()) {
    for (const Holdings holdings : allHoldings()) {
      const std::size_t size = IoPool::kDefaultMaxBatchSize;
      checkReaderCase(frameType, holdings, "RoundRobin", false, size, failures);
      checkReaderCase(frameType, holdings, "RoundRobin", true, size, failures);
      checkReaderCase(frameType, holdings, "Halo", false, size, failures);
      checkReaderCase(frameType, holdings, "InefficientDistribution", false, size, failures);
      checkReaderCase(frameType, holdings, "SelectedRanks", true, size, failures);
    }
  }
  expectNoFailures(failures);
}

inline void testWriterPath() {
  FailureCounter failures;
  for (const std::string & frameType : frameTypes()) {
    for (const Holdings holdings : allHoldings()) {
      const std::size_t size = IoPool::kDefaultMaxBatchSize;
      checkWriterCase(frameType, holdings, "RoundRobin", size, failures);
      checkWriterCase(frameType, holdings, "Halo", size, failures);
      checkWriterCase(frameType, holdings, "InefficientDistribution", size, failures);
    }
  }
  expectNoFailures(failures);
}

// A max batch size of 1 moves one column per exchange, so a type with several columns takes
// several exchanges (with the default, all of a type's columns go in one). How the columns are
// moved does not depend on the distribution, so one distribution is enough for each path: the
// reader's and the writer's. The checks that only depend on where the rows go are not repeated.
//
// The other size is twice the most rows any rank moves when rank 0 holds every row (17). The
// ranks do not move the same number of rows (with the uneven holdings, rank 0 moves 13, the even
// ranks 5 and the odd ranks none), but all of them take part in the same exchanges, and the
// three int columns are moved in a batch of two and then a batch of one.
inline void testSmallMaxBatchSize() {
  FailureCounter failures;
  for (const std::string & frameType : frameTypes()) {
    for (const Holdings holdings : allHoldings()) {
      for (const std::size_t size : {std::size_t{1}, std::size_t{34}}) {
        checkReaderCase(frameType, holdings, "RoundRobin", true, size, failures);
        checkWriterCase(frameType, holdings, "RoundRobin", size, failures);
      }
    }
  }
  expectNoFailures(failures);
}

// The max batch size is set in the "io pool" section of the YAML, and has a default.
inline void testMaxBatchSizeParameter() {
  IoPool::IoPoolParameters defaults;
  defaults.validateAndDeserialize(eckit::LocalConfiguration());
  EXPECT_EQUAL(defaults.maxBatchSize.value(), IoPool::kDefaultMaxBatchSize);

  eckit::LocalConfiguration config;
  config.set("max batch size", 12345);
  IoPool::IoPoolParameters set;
  set.validateAndDeserialize(config);
  EXPECT_EQUAL(set.maxBatchSize.value(), std::size_t{12345});
}

// A max batch size that differs between ranks would make them take part in different exchanges,
// so distributeObs stops, on every rank, instead.
inline void testMaxBatchSizeMustMatch() {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  if (comm.size() < 2) return;
  const std::unique_ptr<DistributionParametersBase> params = makeDistParams("RoundRobin");
  std::unique_ptr<osdf::IFrame> frame =
      makeFrame("FrameRows", localRowIds(Holdings::Uneven, comm.rank()));
  std::shared_ptr<Distribution> dist = makeIdentity(comm, frame->numRows());
  std::vector<std::size_t> recNums;
  EXPECT_THROWS_AS(reader::distributeObs(*params, comm, {}, dist, frame, recNums,
                                         static_cast<std::size_t>(comm.rank()) + 1),
                   eckit::Exception);
}

}  // namespace distributeobsexchangeplan

// -----------------------------------------------------------------------------
class DistributeObsExchangePlan : public oops::Test {
 public:
  DistributeObsExchangePlan() {}
  virtual ~DistributeObsExchangePlan() {}

 private:
  std::string testid() const override {return "test::DistributeObsExchangePlan";}

  void register_tests() const override {
    std::vector<eckit::testing::Test>& ts = eckit::testing::specification();

    ts.emplace_back(CASE("ioda/DistributeObsExchangePlan/testReaderPath")
      { distributeobsexchangeplan::testReaderPath(); });
    ts.emplace_back(CASE("ioda/DistributeObsExchangePlan/testWriterPath")
      { distributeobsexchangeplan::testWriterPath(); });
    ts.emplace_back(CASE("ioda/DistributeObsExchangePlan/testSmallMaxBatchSize")
      { distributeobsexchangeplan::testSmallMaxBatchSize(); });
    ts.emplace_back(CASE("ioda/DistributeObsExchangePlan/testMaxBatchSizeParameter")
      { distributeobsexchangeplan::testMaxBatchSizeParameter(); });
    ts.emplace_back(CASE("ioda/DistributeObsExchangePlan/testMaxBatchSizeMustMatch")
      { distributeobsexchangeplan::testMaxBatchSizeMustMatch(); });
  }

  void clear() const override {}
};

// -----------------------------------------------------------------------------

}  // namespace test
}  // namespace ioda
