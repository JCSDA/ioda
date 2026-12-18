/*
 * (C) Copyright 2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <cstddef>
#include <vector>

namespace ioda {
namespace test {

/// \brief Number of rows each rank holds before rows are moved between ranks (the rows an io
/// pool member has read). Shared by the distributeObs and RowExchangePlan tests.
enum class Holdings {
  Uneven,    // rank 0 holds the most, odd ranks hold nothing
  RankZero,  // only rank 0 holds rows (an io pool of one)
  None,      // no rank holds any rows
};

inline const char * name(const Holdings holdings) {
  switch (holdings) {
    case Holdings::Uneven:   return "uneven";
    case Holdings::RankZero: return "rank zero";
    case Holdings::None:     return "none";
  }
  return "";
}

inline std::size_t numRowsHeld(const Holdings holdings, const int rank) {
  switch (holdings) {
    case Holdings::Uneven:   return rank == 0 ? 13 : (rank % 2 == 1 ? 0 : 5);
    case Holdings::RankZero: return rank == 0 ? 17 : 0;
    case Holdings::None:     return 0;
  }
  return 0;
}

inline const std::vector<Holdings> & allHoldings() {
  static const std::vector<Holdings> holdings = {Holdings::Uneven, Holdings::RankZero,
                                                 Holdings::None};
  return holdings;
}

}  // namespace test
}  // namespace ioda
