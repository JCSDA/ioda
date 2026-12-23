/*
 * (C) Copyright 2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "eckit/mpi/Comm.h"
#include "eckit/testing/Test.h"

#include "ioda/reader/distribute/osdfDistributeUtils.hpp"
#include "ioda/test/reader/MpiFailureCounter.h"
#include "ioda/test/reader/RankHoldings.h"

#include "oops/mpi/mpi.h"
#include "oops/runs/Test.h"
#include "oops/util/Logger.h"

namespace ioda {
namespace test {

// How the rows held on each rank are gathered into the global row order.
enum class GatherOrder { RankOrder, Reversed };

// Which global rows each rank selects, and in what order.
enum class Selection {
  RoundRobin,          // row g goes to rank g % P, ascending (non-overlapping)
  Interleaved,         // as RoundRobin, but the wanted order alternates between source ranks,
                       // as when a record's locations are split across io pool ranks and
                       // makeRecordsContiguous puts them together
  Overlapping,         // each rank takes a window of rows that overlaps its neighbours (Halo)
  FirstRankOnly,       // rank 0 takes every row, the other ranks take nothing
};

std::vector<std::size_t> selectRows(const Selection selection,
                                    const std::vector<std::int64_t> & globalTags,
                                    const int rank, const int size) {
  const std::size_t numGlobal = globalTags.size();
  std::vector<std::size_t> rows;
  switch (selection) {
    case Selection::RoundRobin:
      for (std::size_t g = 0; g < numGlobal; ++g) {
        if (static_cast<int>(g % size) == rank) rows.push_back(g);
      }
      break;
    case Selection::Interleaved: {
      // Bucket this rank's round-robin rows by source rank, then take one row from each
      // source in turn: [src a, src b, src a, src b, ...]. Rows arrive grouped by source, so
      // the plan has to move rows both forwards and backwards to give this order.
      std::vector<std::vector<std::size_t>> bySource(size);
      for (std::size_t g = 0; g < numGlobal; ++g) {
        if (static_cast<int>(g % size) == rank) {
          bySource[reader::sourceTagRank(globalTags[g])].push_back(g);
        }
      }
      for (std::size_t k = 0; ; ++k) {
        bool tookAny = false;
        for (const auto & bucket : bySource) {
          if (k < bucket.size()) {
            rows.push_back(bucket[k]);
            tookAny = true;
          }
        }
        if (!tookAny) break;
      }
      break;
    }
    case Selection::Overlapping: {
      if (numGlobal == 0) break;
      // A window of about 2/P of the rows, starting at this rank's share, wrapping around.
      const std::size_t start = (numGlobal * rank) / size;
      const std::size_t width = std::min(numGlobal, 2 * numGlobal / size + 1);
      for (std::size_t k = 0; k < width; ++k) rows.push_back((start + k) % numGlobal);
      break;
    }
    case Selection::FirstRankOnly:
      if (rank == 0) {
        for (std::size_t g = 0; g < numGlobal; ++g) rows.push_back(g);
      }
      break;
  }
  return rows;
}

// Column values for testing exchangeColumns. Each value is built from the rank holding the row
// and the row's local index, so any rank can work out what it should receive for a global row
// from that row's source tag.
template <typename T> T columnValue(int rank, std::size_t row);

template <> inline int columnValue<int>(const int rank, const std::size_t row) {
  return rank * 1000 + static_cast<int>(row);
}
template <> inline std::int64_t columnValue<std::int64_t>(const int rank, const std::size_t row) {
  return 3 * reader::encodeSourceTag(rank, row) + 1;
}
template <> inline float columnValue<float>(const int rank, const std::size_t row) {
  return static_cast<float>(rank) + 0.25f * static_cast<float>(row);
}
template <> inline char columnValue<char>(const int rank, const std::size_t row) {
  return static_cast<char>('A' + (7 * rank + static_cast<int>(row)) % 26);
}
// Strings of varying length, including empty ones.
template <> inline std::string columnValue<std::string>(const int rank, const std::size_t row) {
  if ((rank + row) % 4 == 0) return "";
  return std::to_string(rank) + ":" + std::to_string(row) + std::string(row % 3, 'x');
}

const char * name(const GatherOrder order) {
  return order == GatherOrder::RankOrder ? "rank order" : "reversed";
}

const char * name(const Selection selection) {
  switch (selection) {
    case Selection::RoundRobin:    return "round robin";
    case Selection::Interleaved:   return "interleaved";
    case Selection::Overlapping:   return "overlapping";
    case Selection::FirstRankOnly: return "first rank only";
  }
  return "";
}

// Exchange a single column of type T with the plan and check every rank got the values of the
// rows it selected, in its order. With allEmpty, every value is an empty string (string columns
// only).
template <typename T>
void checkColumnExchange(const reader::RowExchangePlan & plan,
                         const std::vector<std::int64_t> & globalTags,
                         const std::vector<std::size_t> & localLocIndices,
                         const std::size_t numLocal, const std::string & context,
                         FailureCounter & failures, const bool allEmpty = false) {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  std::vector<T> local(numLocal);
  for (std::size_t i = 0; i < numLocal; ++i) {
    local[i] = allEmpty ? T() : columnValue<T>(comm.rank(), i);
  }
  std::vector<std::vector<T>> outCols;
  reader::exchangeColumns(comm, plan, std::vector<std::vector<T>>{local}, outCols);
  failures.check(outCols.size() == 1, context, "number of columns");
  const std::vector<T> out = outCols.empty() ? std::vector<T>() : outCols[0];
  failures.check(out.size() == localLocIndices.size(), context, "column length");
  for (std::size_t i = 0; i < std::min(out.size(), localLocIndices.size()); ++i) {
    const std::int64_t tag = globalTags[localLocIndices[i]];
    const T expected = allEmpty ? T() :
        columnValue<T>(reader::sourceTagRank(tag), reader::sourceTagLocalRow(tag));
    failures.check(out[i] == expected, context, "column value in output row " + std::to_string(i));
  }
}

// Exchange several columns of type T at once with exchangeColumns and check each one holds the
// values of the rows this rank selected, in its order. Column c is offset from column 0 so that
// values landing in the wrong column are detected.
template <typename T>
void checkColumnsExchange(const reader::RowExchangePlan & plan,
                          const std::vector<std::int64_t> & globalTags,
                          const std::vector<std::size_t> & localLocIndices,
                          const std::size_t numLocal, const std::size_t numColumns,
                          const std::string & context, FailureCounter & failures) {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  std::vector<std::vector<T>> local(numColumns, std::vector<T>(numLocal));
  for (std::size_t c = 0; c < numColumns; ++c) {
    for (std::size_t i = 0; i < numLocal; ++i) {
      local[c][i] = columnValue<T>(comm.rank(), i + c);
    }
  }
  std::vector<std::vector<T>> out;
  reader::exchangeColumns(comm, plan, local, out);
  failures.check(out.size() == numColumns, context, "number of columns");
  for (std::size_t c = 0; c < std::min(out.size(), numColumns); ++c) {
    failures.check(out[c].size() == localLocIndices.size(), context, "column length");
    for (std::size_t i = 0; i < std::min(out[c].size(), localLocIndices.size()); ++i) {
      const std::int64_t tag = globalTags[localLocIndices[i]];
      const T expected =
          columnValue<T>(reader::sourceTagRank(tag), reader::sourceTagLocalRow(tag) + c);
      failures.check(out[c][i] == expected, context,
                     "column " + std::to_string(c) + " value in output row " + std::to_string(i));
    }
  }
}

void checkExchange(const Holdings holdings, const GatherOrder gatherOrder,
                   const Selection selection, FailureCounter & failures) {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  const int rank = comm.rank();
  const int size = comm.size();
  const std::string context = std::string("holdings ") + name(holdings) + ", gather " +
      name(gatherOrder) + ", selection " + name(selection);

  // Tag this rank's rows and gather the tags into the global row order.
  const std::size_t numLocal = numRowsHeld(holdings, rank);
  const std::vector<std::int64_t> localTags = reader::makeSourceTags(rank, numLocal);
  std::vector<std::int64_t> globalTags = localTags;
  oops::mpi::allGatherv(comm, globalTags);
  if (gatherOrder == GatherOrder::Reversed) std::reverse(globalTags.begin(), globalTags.end());

  const std::vector<std::size_t> localLocIndices =
      selectRows(selection, globalTags, rank, size);

  const reader::RowExchangePlan plan =
      reader::buildRowExchangePlan(comm, globalTags, localLocIndices, numLocal);

  // The plan's own bookkeeping.
  failures.check(plan.numLocalRows == numLocal, context, "numLocalRows");
  failures.check(plan.numRecvRows() == localLocIndices.size(), context, "numRecvRows");
  failures.check(plan.sendCounts.size() == static_cast<std::size_t>(size), context,
                 "sendCounts size");
  failures.check(plan.recvCounts.size() == static_cast<std::size_t>(size), context,
                 "recvCounts size");
  std::size_t numSent = plan.numSendRows();
  std::size_t numWanted = localLocIndices.size();
  comm.allReduceInPlace(numSent, eckit::mpi::sum());
  comm.allReduceInPlace(numWanted, eckit::mpi::sum());
  failures.check(numSent == numWanted, context, "total rows sent != total rows wanted");

  // Move a column with the plan directly. Each local value is its own source tag, so after the
  // exchange output row i must hold the tag of the global row this rank asked for in position i.
  std::vector<std::int64_t> sendBuf(plan.numSendRows());
  for (std::size_t i = 0; i < plan.numSendRows(); ++i) {
    sendBuf[i] = localTags[plan.sendRows[i]];
  }
  std::vector<std::int64_t> recvBuf(plan.numRecvRows());
  comm.allToAllv(sendBuf.data(), plan.sendCounts.data(), plan.sendDispls.data(),
                 recvBuf.data(), plan.recvCounts.data(), plan.recvDispls.data());
  for (std::size_t i = 0; i < std::min(plan.numRecvRows(), localLocIndices.size()); ++i) {
    failures.check(recvBuf[plan.recvPerm[i]] == globalTags[localLocIndices[i]], context,
                   "source tag in output row " + std::to_string(i));
  }

  // Within each source rank, the requests are laid out in the order this rank wants them, so
  // the receive buffer is already in output order exactly when the source ranks of the wanted
  // rows never decrease.
  bool expectIdentity = true;
  for (std::size_t i = 1; i < localLocIndices.size(); ++i) {
    if (reader::sourceTagRank(globalTags[localLocIndices[i]]) <
        reader::sourceTagRank(globalTags[localLocIndices[i - 1]])) {
      expectIdentity = false;
    }
  }
  failures.check(plan.recvPermIsIdentity == expectIdentity, context, "recvPermIsIdentity");

  // Make sure the interleaved case really needs reordering somewhere. With the uneven holdings
  // and 3 or more ranks, rank 0's rows come from two sources (ranks 0 and 2).
  if (selection == Selection::Interleaved && holdings == Holdings::Uneven && size >= 3) {
    int anyReordered = plan.recvPermIsIdentity ? 0 : 1;
    comm.allReduceInPlace(anyReordered, eckit::mpi::max());
    failures.check(anyReordered == 1, context, "no rank needed reordering");
  }

  // Move a single column of each OSDF column type.
  checkColumnExchange<int>(plan, globalTags, localLocIndices, numLocal,
                           context + ", int", failures);
  checkColumnExchange<std::int64_t>(plan, globalTags, localLocIndices, numLocal,
                                    context + ", int64", failures);
  checkColumnExchange<float>(plan, globalTags, localLocIndices, numLocal,
                             context + ", float", failures);
  checkColumnExchange<char>(plan, globalTags, localLocIndices, numLocal,
                            context + ", char", failures);
  checkColumnExchange<std::string>(plan, globalTags, localLocIndices, numLocal,
                                   context + ", string", failures);

  // Move several columns at once, including none. (One column is covered by checkColumnExchange.)
  for (const std::size_t numColumns : {std::size_t{0}, std::size_t{3}}) {
    const std::string cols = context + ", " + std::to_string(numColumns) + " columns";
    checkColumnsExchange<int>(plan, globalTags, localLocIndices, numLocal, numColumns,
                              cols + ", int", failures);
    checkColumnsExchange<std::int64_t>(plan, globalTags, localLocIndices, numLocal, numColumns,
                                       cols + ", int64", failures);
    checkColumnsExchange<float>(plan, globalTags, localLocIndices, numLocal, numColumns,
                                cols + ", float", failures);
    checkColumnsExchange<char>(plan, globalTags, localLocIndices, numLocal, numColumns,
                               cols + ", char", failures);
    checkColumnsExchange<std::string>(plan, globalTags, localLocIndices, numLocal, numColumns,
                                      cols + ", string", failures);
  }

  // The batch size is set from the largest number of rows any rank moves, so this must be the
  // same on every rank (see testColumnsPerBatch for how it is used).
  std::size_t maxRows = std::max(plan.numSendRows(), plan.numRecvRows());
  comm.allReduceInPlace(maxRows, eckit::mpi::max());
  failures.check(plan.maxExchangeRows == maxRows, context, "maxExchangeRows");
}

// How many columns fit in a batch, given the largest number of rows any rank sends or receives.
void testColumnsPerBatch() {
  reader::RowExchangePlan plan;
  plan.maxExchangeRows = 10;
  EXPECT_EQUAL(plan.columnsPerBatch(100), std::size_t{10});  // exactly fills the limit
  EXPECT_EQUAL(plan.columnsPerBatch(105), std::size_t{10});  // the remainder holds no more column
  EXPECT_EQUAL(plan.columnsPerBatch(10), std::size_t{1});
  EXPECT_EQUAL(plan.columnsPerBatch(1), std::size_t{1});     // a column is always moved, even if
  EXPECT_EQUAL(plan.columnsPerBatch(0), std::size_t{1});     // it alone exceeds the limit
  plan.maxExchangeRows = 0;                                  // no rows on any rank
  EXPECT_EQUAL(plan.columnsPerBatch(100), std::size_t{100});
}

void testSourceTags() {
  for (const int rank : {0, 1, 7, 4095}) {
    for (const std::size_t row : {std::size_t{0}, std::size_t{1}, std::size_t{729000},
                                  std::size_t{4294967295u}}) {
      const std::int64_t tag = reader::encodeSourceTag(rank, row);
      EXPECT_EQUAL(reader::sourceTagRank(tag), rank);
      EXPECT_EQUAL(reader::sourceTagLocalRow(tag), row);
    }
  }
}

void testAllEmptyStrings() {
  // A string column whose values are all empty sends and receives no characters at all.
  const eckit::mpi::Comm & comm = oops::mpi::world();
  FailureCounter failures;
  for (const Selection selection : {Selection::RoundRobin, Selection::Interleaved,
                                    Selection::Overlapping}) {
    const std::size_t numLocal = numRowsHeld(Holdings::Uneven, comm.rank());
    std::vector<std::int64_t> globalTags = reader::makeSourceTags(comm.rank(), numLocal);
    oops::mpi::allGatherv(comm, globalTags);
    const std::vector<std::size_t> localLocIndices =
        selectRows(selection, globalTags, comm.rank(), comm.size());
    const reader::RowExchangePlan plan =
        reader::buildRowExchangePlan(comm, globalTags, localLocIndices, numLocal);
    checkColumnExchange<std::string>(plan, globalTags, localLocIndices, numLocal,
                                     std::string("all empty strings, selection ") +
                                     name(selection), failures, true);
  }
  expectNoFailures(failures);
}

void testAllCombinations() {
  FailureCounter failures;
  for (const Holdings holdings : allHoldings()) {
    for (const GatherOrder order : {GatherOrder::RankOrder, GatherOrder::Reversed}) {
      for (const Selection selection : {Selection::RoundRobin, Selection::Interleaved,
                                        Selection::Overlapping, Selection::FirstRankOnly}) {
        checkExchange(holdings, order, selection, failures);
      }
    }
  }
  expectNoFailures(failures);
}

// -----------------------------------------------------------------------------
class RowExchangePlan : public oops::Test {
 public:
  RowExchangePlan() {}
  virtual ~RowExchangePlan() {}

 private:
  std::string testid() const override {return "test::RowExchangePlan";}

  void register_tests() const override {
    std::vector<eckit::testing::Test>& ts = eckit::testing::specification();

    ts.emplace_back(CASE("ioda/RowExchangePlan/testSourceTags")
      { testSourceTags(); });
    ts.emplace_back(CASE("ioda/RowExchangePlan/testAllCombinations")
      { testAllCombinations(); });
    ts.emplace_back(CASE("ioda/RowExchangePlan/testAllEmptyStrings")
      { testAllEmptyStrings(); });
    ts.emplace_back(CASE("ioda/RowExchangePlan/testColumnsPerBatch")
      { testColumnsPerBatch(); });
  }

  void clear() const override {}
};

// -----------------------------------------------------------------------------

}  // namespace test
}  // namespace ioda
