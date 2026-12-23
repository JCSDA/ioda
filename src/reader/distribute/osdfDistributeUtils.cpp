/*
 * (C) Copyright 2025 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */
/// \file osdfDistributeUtils.cpp
/// \brief Utilities for distributing data in IFrame (OSDF) containers across MPI tasks

#include "osdfDistributeUtils.hpp"

#include <algorithm>
#include <limits>
#include <type_traits>
#include <unordered_map>
#include <numeric>
#include <utility>

#include "eckit/exception/Exceptions.h"
#include "eckit/mpi/Comm.h"
#include "ioda/containers/FrameUtils.h"

namespace ioda {
namespace reader {

namespace detail {
  using std::to_string;

  /// An overload of to_string() taking a string and returning the same string.
  std::string to_string(std::string s) {
    return s;
  }
}  // namespace detail

namespace {
// Source tags hold the rank in the upper 32 bits and the local row in the lower 32 bits.
// The use of a 64-bit integer to hold two 32-bit values is done to facilitate the MPI
// transfers of the source tags values.
constexpr int kSourceTagRowBits = 32;
constexpr std::int64_t kSourceTagRowMask = (std::int64_t{1} << kSourceTagRowBits) - 1;

// Exclusive prefix sum of counts, as the displacements for an alltoallv.
std::vector<int> countsToDispls(const std::vector<int> & counts) {
    std::vector<int> displs(counts.size(), 0);
    std::size_t total = 0;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        displs[i] = static_cast<int>(total);
        total += static_cast<std::size_t>(counts[i]);
    }
    // Counts are never negative, so the running total only grows: if the final total fits in
    // an int, so does every displacement before it.
    ASSERT_MSG(total <= static_cast<std::size_t>(std::numeric_limits<int>::max()),
               "RowExchangePlan: count exceeds the range of an MPI int displacement");
    return displs;
}

// Values to send, in the plan's send order (grouped by destination rank).
template <typename T>
std::vector<T> packSendValues(const RowExchangePlan & plan, const std::vector<T> & local) {
    std::vector<T> sendBuf(plan.numSendRows());
    for (std::size_t i = 0; i < plan.numSendRows(); ++i) {
        sendBuf[i] = local[plan.sendRows[i]];
    }
    return sendBuf;
}

// Exchange plain values, leaving the result in receive-buffer order (grouped by source rank).
template <typename T>
std::vector<T> exchangeInRecvOrder(const eckit::mpi::Comm & comm, const RowExchangePlan & plan,
                                   const std::vector<T> & local) {
    const std::vector<T> sendBuf = packSendValues(plan, local);
    std::vector<T> recvBuf(plan.numRecvRows());
    comm.allToAllv(sendBuf.data(), plan.sendCounts.data(), plan.sendDispls.data(),
                   recvBuf.data(), plan.recvCounts.data(), plan.recvDispls.data());
    return recvBuf;
}

// Put a receive buffer into this rank's output order.
template <typename T>
void applyRecvPerm(const RowExchangePlan & plan, std::vector<T> && recvBuf, std::vector<T> & out) {
    if (plan.recvPermIsIdentity) {
        out = std::move(recvBuf);
        return;
    }
    out.resize(plan.numRecvRows());
    for (std::size_t i = 0; i < plan.numRecvRows(); ++i) {
        out[i] = std::move(recvBuf[plan.recvPerm[i]]);
    }
}

// Character counts per rank: the summed string lengths of each rank's block of rows.
std::vector<int> charCountsPerRank(const std::vector<int> & rowCounts,
                                   const std::vector<std::size_t> & lengths) {
    std::vector<int> charCounts(rowCounts.size(), 0);
    std::size_t row = 0;
    for (std::size_t r = 0; r < rowCounts.size(); ++r) {
        std::size_t numChars = 0;
        for (int k = 0; k < rowCounts[r]; ++k, ++row) {
            numChars += lengths[row];
        }
        ASSERT_MSG(numChars <= static_cast<std::size_t>(std::numeric_limits<int>::max()),
                   "exchangeColumns: string column holds too many characters for an MPI int count");
        charCounts[r] = static_cast<int>(numChars);
    }
    return charCounts;
}

// Exchange one string column as its lengths followed by its characters. The character counts
// differ from column to column, so string columns cannot share one alltoallv.
void exchangeStringColumn(const eckit::mpi::Comm & comm, const RowExchangePlan & plan,
                          const std::vector<std::string> & local, std::vector<std::string> & out) {
    std::vector<std::size_t> localLengths(local.size());
    for (std::size_t i = 0; i < local.size(); ++i) {
        localLengths[i] = local[i].size();
    }
    const std::vector<std::size_t> recvLengths = exchangeInRecvOrder(comm, plan, localLengths);

    std::vector<std::size_t> sendLengths(plan.numSendRows());
    std::vector<char> sendChars;
    for (std::size_t i = 0; i < plan.numSendRows(); ++i) {
        const std::string & value = local[plan.sendRows[i]];
        sendLengths[i] = value.size();
        sendChars.insert(sendChars.end(), value.begin(), value.end());
    }
    const std::vector<int> sendCharCounts = charCountsPerRank(plan.sendCounts, sendLengths);
    const std::vector<int> recvCharCounts = charCountsPerRank(plan.recvCounts, recvLengths);
    const std::vector<int> sendCharDispls = countsToDispls(sendCharCounts);
    const std::vector<int> recvCharDispls = countsToDispls(recvCharCounts);
    const std::size_t numRecvChars = recvCharCounts.empty() ? 0 :
        static_cast<std::size_t>(recvCharDispls.back()) +
        static_cast<std::size_t>(recvCharCounts.back());
    std::vector<char> recvChars(numRecvChars);
    comm.allToAllv(sendChars.data(), sendCharCounts.data(), sendCharDispls.data(),
                   recvChars.data(), recvCharCounts.data(), recvCharDispls.data());

    // Rebuild the strings in receive order, then put them in this rank's output order.
    std::vector<std::string> recvBuf(plan.numRecvRows());
    std::size_t offset = 0;
    for (std::size_t i = 0; i < plan.numRecvRows(); ++i) {
        recvBuf[i].assign(recvChars.data() + offset, recvLengths[i]);
        offset += recvLengths[i];
    }
    applyRecvPerm(plan, std::move(recvBuf), out);
}
}  // anonymous namespace

std::int64_t encodeSourceTag(const int rank, const std::size_t localRow) {
    ASSERT(rank >= 0);
    ASSERT(localRow <= static_cast<std::size_t>(kSourceTagRowMask));
    return (static_cast<std::int64_t>(rank) << kSourceTagRowBits) |
           static_cast<std::int64_t>(localRow);
}

int sourceTagRank(const std::int64_t tag) {
    return static_cast<int>(tag >> kSourceTagRowBits);
}

std::size_t sourceTagLocalRow(const std::int64_t tag) {
    return static_cast<std::size_t>(tag & kSourceTagRowMask);
}

std::vector<std::int64_t> makeSourceTags(const int rank, const std::size_t numLocalRows) {
    std::vector<std::int64_t> tags(numLocalRows);
    for (std::size_t i = 0; i < numLocalRows; ++i) {
        tags[i] = encodeSourceTag(rank, i);
    }
    return tags;
}

RowExchangePlan buildRowExchangePlan(const eckit::mpi::Comm & comm,
                                     const std::vector<std::int64_t> & globalSourceTags,
                                     const std::vector<std::size_t> & localLocIndices,
                                     const std::size_t numLocalRows) {
    const std::size_t commSize = comm.size();
    RowExchangePlan plan;

    // Receive side. Count the requested rows by the rank that holds them.
    plan.recvCounts.assign(commSize, 0);
    for (const std::size_t globalRow : localLocIndices) {
        ASSERT_MSG(globalRow < globalSourceTags.size(),
                   "buildRowExchangePlan: selected row is outside the gathered rows");
        const int srcRank = sourceTagRank(globalSourceTags[globalRow]);
        ASSERT(srcRank >= 0 && static_cast<std::size_t>(srcRank) < commSize);
        ++plan.recvCounts[srcRank];
    }
    plan.recvDispls = countsToDispls(plan.recvCounts);

    // Lay out the requests in receive-buffer order: grouped by source rank and, within each
    // source, in the order this rank wants them. Record where each output row will land.
    std::vector<std::size_t> requests(localLocIndices.size());
    plan.recvPerm.resize(localLocIndices.size());
    std::vector<int> cursor = plan.recvDispls;
    for (std::size_t i = 0; i < localLocIndices.size(); ++i) {
        const std::int64_t tag = globalSourceTags[localLocIndices[i]];
        const std::size_t pos = static_cast<std::size_t>(cursor[sourceTagRank(tag)]++);
        requests[pos] = sourceTagLocalRow(tag);
        plan.recvPerm[i] = pos;
        if (pos != i) plan.recvPermIsIdentity = false;
    }

    // Send side. Each rank learns how many of its rows each rank wants, then which ones.
    plan.sendCounts.assign(commSize, 0);
    comm.allToAll(plan.recvCounts, plan.sendCounts);
    plan.sendDispls = countsToDispls(plan.sendCounts);

    const std::size_t numSend = commSize == 0 ? 0 :
        static_cast<std::size_t>(plan.sendDispls.back()) +
        static_cast<std::size_t>(plan.sendCounts.back());
    plan.sendRows.resize(numSend);
    comm.allToAllv(requests.data(), plan.recvCounts.data(), plan.recvDispls.data(),
                   plan.sendRows.data(), plan.sendCounts.data(), plan.sendDispls.data());

    plan.numLocalRows = numLocalRows;
    for (const std::size_t row : plan.sendRows) {
        ASSERT_MSG(row < numLocalRows,
                   "buildRowExchangePlan: a rank requested a row this rank does not hold");
    }

    const std::size_t maxLocalRows = std::max(plan.numSendRows(), plan.numRecvRows());
    comm.allReduce(maxLocalRows, plan.maxExchangeRows, eckit::mpi::max());
    return plan;
}

template <typename T, EnableIfColumnType<T>>
void exchangeColumns(const eckit::mpi::Comm & comm, const RowExchangePlan & plan,
                     const std::vector<std::vector<T>> & local,
                     std::vector<std::vector<T>> & out) {
    const std::size_t numCols = local.size();
    out.assign(numCols, std::vector<T>());
    for (const auto & column : local) {
        ASSERT_MSG(column.size() == plan.numLocalRows,
                   "exchangeColumns: column length does not match the rows the plan was "
                   "built for");
    }
    if constexpr (std::is_same_v<T, std::string>) {
        // String columns are exchanged one at a time (a batch size of 1), as their message
        // sizes depend on the characters they hold.
        for (std::size_t c = 0; c < numCols; ++c) {
            exchangeStringColumn(comm, plan, local[c], out[c]);
        }
    } else {
        if (numCols == 0) return;
        const std::size_t numSend = plan.numSendRows() * numCols;
        const std::size_t numRecv = plan.numRecvRows() * numCols;
        ASSERT_MSG(plan.maxExchangeRows * numCols
                     <= static_cast<std::size_t>(std::numeric_limits<int>::max()),
          "exchangeColumns: too many values for an MPI int count; use a smaller max batch size");

        // Each rank's block holds its columns one after another: the rows for that rank of the
        // first column, then of the second, and so on. The counts and displacements scale by the
        // number of columns.
        const std::size_t numRanks = plan.sendCounts.size();
        std::vector<int> sendCounts(numRanks);
        std::vector<int> sendDispls(numRanks);
        std::vector<int> recvCounts(numRanks);
        std::vector<int> recvDispls(numRanks);
        for (std::size_t r = 0; r < numRanks; ++r) {
            sendCounts[r] = static_cast<int>(plan.sendCounts[r] * numCols);
            sendDispls[r] = static_cast<int>(plan.sendDispls[r] * numCols);
            recvCounts[r] = static_cast<int>(plan.recvCounts[r] * numCols);
            recvDispls[r] = static_cast<int>(plan.recvDispls[r] * numCols);
        }

        std::vector<T> sendBuf(numSend);
        for (std::size_t r = 0; r < numRanks; ++r) {
            const std::size_t first = plan.sendDispls[r];
            const std::size_t numRows = plan.sendCounts[r];
            std::size_t pos = first * numCols;
            for (std::size_t c = 0; c < numCols; ++c) {
                for (std::size_t k = 0; k < numRows; ++k) {
                    sendBuf[pos++] = local[c][plan.sendRows[first + k]];
                }
            }
        }

        std::vector<T> recvBuf(numRecv);
        comm.allToAllv(sendBuf.data(), sendCounts.data(), sendDispls.data(),
                       recvBuf.data(), recvCounts.data(), recvDispls.data());
        std::vector<T>().swap(sendBuf);

        std::vector<std::vector<T>> recvCols(numCols, std::vector<T>(plan.numRecvRows()));
        for (std::size_t r = 0; r < numRanks; ++r) {
            const std::size_t first = plan.recvDispls[r];
            const std::size_t numRows = plan.recvCounts[r];
            std::size_t pos = first * numCols;
            for (std::size_t c = 0; c < numCols; ++c) {
                for (std::size_t k = 0; k < numRows; ++k) {
                    recvCols[c][first + k] = recvBuf[pos++];
                }
            }
        }
        std::vector<T>().swap(recvBuf);

        for (std::size_t c = 0; c < numCols; ++c) {
            applyRecvPerm(plan, std::move(recvCols[c]), out[c]);
        }
    }
}

// The OSDF column types (see EnableIfColumnType).
template void exchangeColumns(const eckit::mpi::Comm &, const RowExchangePlan &,
                              const std::vector<std::vector<int>> &,
                              std::vector<std::vector<int>> &);
template void exchangeColumns(const eckit::mpi::Comm &, const RowExchangePlan &,
                              const std::vector<std::vector<std::int64_t>> &,
                              std::vector<std::vector<std::int64_t>> &);
template void exchangeColumns(const eckit::mpi::Comm &, const RowExchangePlan &,
                              const std::vector<std::vector<float>> &,
                              std::vector<std::vector<float>> &);
template void exchangeColumns(const eckit::mpi::Comm &, const RowExchangePlan &,
                              const std::vector<std::vector<char>> &,
                              std::vector<std::vector<char>> &);
template void exchangeColumns(const eckit::mpi::Comm &, const RowExchangePlan &,
                              const std::vector<std::vector<std::string>> &,
                              std::vector<std::vector<std::string>> &);

void osdfBuildObsGroupingKeys(const osdf::IFrame & srcFrame,
                              const std::vector<std::string> & obsGroupVarList,
                              std::vector<std::string> & groupingKeys) {
    // Walk though each variable and construct the segments of the key values (strings)
    // Append the segments as each variable is encountered.
    for (std::size_t i = 0; i < obsGroupVarList.size(); ++i) {
        // Retrieve the variable values from the obs source and convert
        // those values to strings. Then append those "value" strings from each
        // variable to form the grouping keys.
        std::string obsGroupVarName = obsGroupVarList[i];
        std::string varName = std::string("MetaData/") + obsGroupVarName;
        ASSERT_MSG(srcFrame.hasColumn(varName),
                "Obs grouping variable " + varName + " not found in source frame.");
        auto columnType = srcFrame.getColumnType(varName);

        osdf::FrameUtils::callWithSupportedType(
                columnType,
                [&](auto typeDiscriminator) {
                    typedef decltype(typeDiscriminator) T;
                    std::vector<T> varValues;
                    srcFrame.getColumn(varName, varValues);
                    for (std::size_t j = 0; j < srcFrame.numRows(); ++j) {
                        std::string keySegment = detail::to_string(varValues[j]);
                        if (i == 0) {
                            groupingKeys[j] = keySegment;
                        } else {
                            groupingKeys[j] += ":" + keySegment;
                        }
                    }
                });
    }
}

void osdfAssignRecordNumbers(const osdf::IFrame & srcFrame,
                             const std::vector<std::string> & obsGroupVarList,
                             std::vector<std::size_t> & sourceRecNums) {
    // If the obsGroupVarList is empty, then the obs grouping feature is not being
    // used and the record number assignment can simply be sequential numbering
    // starting with zero. Otherwise, assign unique record numbers to each unique
    // combination of the values in the obsGroupVarList.
    const std::size_t locSize = srcFrame.numRows();
    sourceRecNums.resize(locSize);

    if (obsGroupVarList.size() == 0) {
        // Do not apply obs grouping. Simply assign sequential numbering.
        std::iota(sourceRecNums.begin(), sourceRecNums.end(), 0);
    } else {
        // Apply obs grouping. First convert all of the group variable data values for this
        // frame into string key values. This is done in one call to minimize accessing the
        // frame data for the grouping variables.
        std::vector<std::string> obsGroupingKeys(locSize);
        osdfBuildObsGroupingKeys(srcFrame, obsGroupVarList, obsGroupingKeys);

        std::size_t recnum = 0;
        std::unordered_map<std::string, std::size_t> obsGroupingMap;
        for (std::size_t i = 0; i < locSize; ++i) {
            if (obsGroupingMap.find(obsGroupingKeys[i]) == obsGroupingMap.end()) {
                // key is not present in the map -> assign current record number to
                // the current key and move to the next record number
                obsGroupingMap.insert(
                    std::pair<std::string, std::size_t>(obsGroupingKeys[i], recnum));
                recnum++;
            }
            sourceRecNums[i] = obsGroupingMap.at(obsGroupingKeys[i]);
        }
    }
}

void makeRecordsContiguous(std::vector<std::size_t> & locIndices,
                           std::vector<std::size_t> & recNums) {
    ASSERT(locIndices.size() == recNums.size());
    // Records are numbered in the order they are first seen, so when the records are
    // already contiguous the record numbers are non-decreasing. Nothing to do in that case.
    if (std::is_sorted(recNums.begin(), recNums.end())) {
        return;
    }

    // Sort positions by record number. The stable sort keeps the locations of each record
    // in their current relative order.
    std::vector<std::size_t> order(recNums.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
        [&recNums](std::size_t a, std::size_t b) { return recNums[a] < recNums[b]; });

    std::vector<std::size_t> sortedLocIndices(order.size());
    std::vector<std::size_t> sortedRecNums(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        sortedLocIndices[i] = locIndices[order[i]];
        sortedRecNums[i] = recNums[order[i]];
    }
    locIndices = std::move(sortedLocIndices);
    recNums = std::move(sortedRecNums);
}

void osdfSelectRankData(const std::unique_ptr<osdf::IFrame> &  srcGlobalFrame,
                        std::unique_ptr<osdf::IFrame> &  destRankFrame,
                        const std::string & columnName,
                        const std::vector<std::size_t> & localLocIndices) {
    ASSERT(srcGlobalFrame->hasColumn(columnName));
    ASSERT(!destRankFrame->hasColumn(columnName));  // This function is intended to add a new column
    auto columnType = srcGlobalFrame->getColumnType(columnName);
    auto columnUnit = srcGlobalFrame->getColumnUnits(columnName);
    osdf::FrameUtils::callWithSupportedType(
        columnType,
        [&](auto typeDiscriminator) {
            using T = decltype(typeDiscriminator);
            std::vector<T> srcValues;
            srcGlobalFrame->getColumn(columnName, srcValues);
            std::vector<T> destValues;
            destValues.reserve(localLocIndices.size());
            for (auto globalIndex : localLocIndices) {
                destValues.push_back(srcValues[globalIndex]);
            }
            destRankFrame->appendNewColumn(columnName, destValues, columnUnit);
        });
}

}  // namespace reader
}  // namespace ioda
