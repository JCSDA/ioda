/*
 * (C) Copyright 2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <stdexcept>
#include <string>

#include "eckit/config/LocalConfiguration.h"

#include "oops/test/interface/ObsTestsFixture.h"
#include "oops/test/TestEnvironment.h"

#include "ioda/IodaTrait.h"
#include "ioda/ObsSpace.h"
#include "IodaTestUtils.h"

namespace ioda {
namespace test {

// -----------------------------------------------------------------------------
/// \brief Fixture holding one ioda::ObsSpace per observer in the test configuration.
///
/// \details
/// This is a thin layer over the oops ObsTestsFixture, which builds and owns the obs
/// spaces. Before the oops fixture is first used, the test configuration held by
/// ::test::TestEnvironment is replaced by a copy whose "observations.observers" list
/// has been through observerConfigs. That adds the ioda-specific handling (rejection
/// of the bare-list "observations" layout, and the test-wide container selection
/// with the IODA_TEST_CONTAINER environment variable) to the configuration the oops
/// fixture builds the obs spaces from.
///
/// Because the test configuration is replaced, do not hold a reference to
/// ::test::TestEnvironment::config() across the first call to this fixture.
///
/// config(jj) returns the jj-th observer configuration, whose "obs space" section
/// carries the defaults that were applied when the jj-th obs space was built.
class ObsSpaceTestFixture {
  typedef ::test::ObsTestsFixture<ioda::IodaTrait> OopsFixture_;

 public:
  static ioda::ObsSpace & obspace(const std::size_t jj) {
    prepareConfig();
    if (jj >= OopsFixture_::obspace().size()) {
      throw std::out_of_range("ObsSpaceTestFixture::obspace: index " + std::to_string(jj) +
                              " is out of range");
    }
    return (*(OopsFixture_::obspace().begin() + jj))->obsspace();
  }
  static const eckit::LocalConfiguration & config(const std::size_t jj) {
    prepareConfig();
    return OopsFixture_::config(jj);
  }
  static std::size_t size() {
    prepareConfig();
    return OopsFixture_::obspace().size();
  }

  /// Save and destroy the obs spaces. No other member may be called after this.
  static void cleanup() {OopsFixture_::reset();}

 private:
  /// Replace the test configuration, once, before the oops fixture is first used.
  static void prepareConfig() {
    static const bool prepared = [] {
      eckit::LocalConfiguration conf(::test::TestEnvironment::config());
      conf.set("observations.observers", observerConfigs(conf));
      ::test::TestEnvironment::getInstance().setup(conf);
      return true;
    }();
    (void)prepared;
  }
};

// -----------------------------------------------------------------------------

}  // namespace test
}  // namespace ioda
