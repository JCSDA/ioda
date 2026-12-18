/*
 * (C) Copyright 2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <cstddef>
#include <iostream>
#include <string>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "eckit/mpi/Comm.h"
#include "eckit/testing/Test.h"

#include "oops/mpi/mpi.h"

namespace ioda {
namespace test {

/// \brief Counts failed checks on this rank, for tests that make MPI collective calls.
/// \details A failed EXPECT throws on only the ranks where the check fails, so the other ranks
/// carry on into the next collective call and the test hangs. Instead, record each check here
/// and call expectNoFailures once every rank has finished its collective calls. Failures are
/// printed to stderr with the rank and the context given, up to a limit per rank.
class FailureCounter {
 public:
  void check(const bool ok, const std::string & context, const std::string & what) {
    if (ok) return;
    if (count_ < maxReported_) {
      std::cerr << "Rank " << oops::mpi::world().rank() << ": " << context << ": " << what
                << std::endl;
    }
    ++count_;
  }
  std::size_t count() const { return count_; }

 private:
  std::size_t count_ = 0;
  static constexpr std::size_t maxReported_ = 20;
};

/// \brief Collective: sum the failure counts from every rank and expect none.
inline void expectNoFailures(const FailureCounter & failures,
                             const eckit::mpi::Comm & comm = oops::mpi::world()) {
  std::size_t total = failures.count();
  comm.allReduceInPlace(total, eckit::mpi::sum());
  EXPECT_EQUAL(total, std::size_t{0});
}

}  // namespace test
}  // namespace ioda
