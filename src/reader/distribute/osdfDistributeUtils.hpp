#pragma once
/*
 * (C) Copyright 2025 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */
/// \file osdfDistributeUtils.hpp
/// \brief Utilities for distributing data in IFrame (OSDF) containers across MPI tasks

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "ioda/containers/IFrame.h"

namespace eckit {
namespace mpi {
class Comm;
}  // namespace mpi
}  // namespace eckit

namespace ioda {
namespace reader {

/// @brief Communication schedule for moving rows between MPI ranks with alltoallv.
/// @detail The plan records which of this rank's local rows go to which destination ranks
/// (the send side), and how many rows arrive from each source rank and where each one belongs
/// in this rank's output (the receive side). It depends only on where the rows live and where
/// they are going, not on any column values, so it is built once and reused for every column.
/// All counts and displacements are in rows.
struct RowExchangePlan {
  /// Local row indices on this rank, in send order: grouped by destination rank, in rank order.
  /// A row going to several ranks (overlapping distributions) appears once per destination.
  std::vector<std::size_t> sendRows;
  /// Number of rows sent to each rank, and where each rank's block starts in the send buffer.
  std::vector<int> sendCounts;
  std::vector<int> sendDispls;
  /// Number of rows received from each rank, and where each rank's block starts in the
  /// receive buffer.
  std::vector<int> recvCounts;
  std::vector<int> recvDispls;
  /// Output row i of this rank is element recvPerm[i] of the receive buffer.
  std::vector<std::size_t> recvPerm;
  /// True when recvPerm[i] == i for all i, so the receive buffer is already in output order.
  bool recvPermIsIdentity = true;
  /// Number of rows this rank holds, so the length every column passed to exchangeColumn must have.
  std::size_t numLocalRows = 0;

  std::size_t numSendRows() const { return sendRows.size(); }
  std::size_t numRecvRows() const { return recvPerm.size(); }
};

/// @brief Encode a (rank, local row) pair as one 64-bit source tag
/// @detail Source tags are gathered alongside the columns used to compute the MPI distribution,
/// using the same allGatherv as those columns. The gathered tags then name, for each global row,
/// the rank and local row that supplied it, in whatever order the input distribution gathers.
std::int64_t encodeSourceTag(int rank, std::size_t localRow);
int sourceTagRank(std::int64_t tag);
std::size_t sourceTagLocalRow(std::int64_t tag);

/// @brief Create the source tags for this rank's local rows (0 to numLocalRows-1)
std::vector<std::int64_t> makeSourceTags(int rank, std::size_t numLocalRows);

/// @brief Build the plan that moves rows from where they live to the ranks that selected them
/// @detail This is a collective call on comm. Each rank states which global rows it wants
/// (localLocIndices, in the order it wants them) and the plan inverts that into what each rank
/// must send: the requests are bucketed by the rank that holds each row, exchanged with
/// alltoall (counts) and alltoallv (local row indices).
/// @param[in] comm              Communicator holding all the ranks involved
/// @param[in] globalSourceTags  Gathered source tag of every global row (see makeSourceTags)
/// @param[in] localLocIndices   Global row indices selected by this rank, in output order
/// @param[in] numLocalRows      Number of rows this rank holds (used to check the requests)
RowExchangePlan buildRowExchangePlan(const eckit::mpi::Comm & comm,
                                     const std::vector<std::int64_t> & globalSourceTags,
                                     const std::vector<std::size_t> & localLocIndices,
                                     std::size_t numLocalRows);

/// @brief Constrains a function template to the OSDF column value types, so that using any other
/// type is a compile-time error at the call site.
/// @note Temporary: this has the same form as osdf::EnableIfSupported, which is being added to
/// FrameUtils.h along with a single list of the supported types. Once that is available,
/// replace EnableIfColumnType with osdf::EnableIfSupported and remove these definitions.
template <typename T>
inline constexpr bool isColumnType_v =
    std::is_same_v<T, int> || std::is_same_v<T, std::int64_t> || std::is_same_v<T, float> ||
    std::is_same_v<T, char> || std::is_same_v<T, std::string>;

template <typename T>
using EnableIfColumnType = std::enable_if_t<isColumnType_v<T>, bool>;

/// @brief Move one column's values to the ranks that selected them, using a RowExchangePlan
/// @detail This is a collective call on comm, with the same plan on every rank. The values for
/// this rank's local rows are packed in the plan's send order, exchanged with one alltoallv and,
/// if the plan needs it, put into this rank's output order. Strings are exchanged as their
/// lengths followed by their characters. T must be one of the OSDF column value types.
/// @param[in]  comm   Communicator the plan was built on
/// @param[in]  plan   Plan from buildRowExchangePlan
/// @param[in]  local  Column values for the rows this rank holds (plan.numLocalRows of them)
/// @param[out] out    Column values for the rows this rank selected, in its output order
template <typename T, EnableIfColumnType<T> = true>
void exchangeColumn(const eckit::mpi::Comm & comm, const RowExchangePlan & plan,
                    const std::vector<T> & local, std::vector<T> & out);

/// @brief build a list of keys based on the obs grouping variables
/// @note This function is an OSDF adaptation of a similar function in ReaderPoolUtils.h
/// @param[in] srcFrame IFrame object holding only filtered obs source data
/// @param[in] obsGroupVarList List of grouping vars from YAML spec
/// @param[out] groupingKeys Output strings that hold tuple values based on the obs grouping vars
void osdfBuildObsGroupingKeys(const osdf::IFrame & srcFrame,
                              const std::vector<std::string> & obsGroupVarList,
                              std::vector<std::string> & groupingKeys);

/// @brief Assign record numbers based on the obs grouping (if specified)
/// @detail If obs grouping is specified, then form the groups and generate record numbers
/// accordingly. That is, one unique record number per group. If obs grouping is not specified,
/// simply generate sequential record numbers starting with zero (ie, one-to-one mapping
/// with the location indices). This function assumes the data in the IFrame has already
/// been QC filtered, so no rows need to be skipped. (eg., are outside the timing window).
/// @note This function is an OSDF adaptation of a similar function in ReaderPoolUtils.h
/// @param[in]  srcFrame       IFrame object holding only filtered obs source data
/// @param[in]  obsGroupVarList List of grouping vars from YAML spec
/// "obs space.obsdatain.obsgrouping.group variables"
/// @param[out] sourceRecNums  Assigned record number for each location/row in the IFrame
void osdfAssignRecordNumbers(const osdf::IFrame & srcFrame,
                             const std::vector<std::string> & obsGroupVarList,
                             std::vector<std::size_t> & sourceRecNums);

/// @brief Reorder this rank's locations so that the locations of each record are contiguous
/// @detail Stable sort of the locations by record number. Locations within a record keep
/// their relative order, and nothing changes when the records are already contiguous.
/// @param[in,out] locIndices  Global indexes of the locations assigned to this rank
/// @param[in,out] recNums     Record number of each location in locIndices
void makeRecordsContiguous(std::vector<std::size_t> & locIndices,
                           std::vector<std::size_t> & recNums);

/// @brief Add a new column to a rank-specific IFrame, based on selecting rows from a global IFrame
/// @detail After a Distribution object has produced the sourceRecNums vector, this function
/// is used to select the rows from a global IFrame that correspond to a specific rank.
/// @param[in]  srcGlobalFrame     IFrame object holding ALL locations/rows of columnName
/// @param[out] destRankFrame      IFrame object to hold only the locations for this rank
/// @param[in]  columnName         Name of the column being worked on
/// @param[in]  localLocIndices    List of global indexes asssigned to this rank
void osdfSelectRankData(const std::unique_ptr<osdf::IFrame> & srcGlobalFrame,
                        std::unique_ptr<osdf::IFrame> & destRankFrame,
                        const std::string & columnName,
                        const std::vector<std::size_t> & localLocIndices);

}  // namespace reader
}  // namespace ioda
