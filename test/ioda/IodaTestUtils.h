/*
 * (C) Crown copyright 2026 Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */


#pragma once

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "eckit/config/Configuration.h"
#include "eckit/config/LocalConfiguration.h"
#include "eckit/exception/Exceptions.h"

#include "oops/base/ObsSpaces.h"

namespace ioda {
namespace test {

// Returns true if the same elements exist in both vectors with the same multiplicities
// but not necessarily in the same order
bool unorderedVectorComparison(std::vector<std::string> firstVector,
                               std::vector<std::string> secondVector) {
  std::sort(firstVector.begin(), firstVector.end());
  std::sort(secondVector.begin(), secondVector.end());
  return (firstVector == secondVector);
}

// -----------------------------------------------------------------------------
/// \brief Insert a tag into the output file name of an obs space configuration.
///
/// \details
/// Inserts \p tag ahead of the file name suffix, so that "testoutput/diagout.nc4"
/// becomes "testoutput/diagout_osdf.nc4". Does nothing if the obs space writes no
/// output file. The IO pool appends its own "_0000", "_0001", ... after the tag, which
/// is the base path form that tools/ioda_compare_obs.py expands.
///
/// \param obsConf an individual "obs space" configuration, updated in place
/// \param tag the string to insert, including any leading separator
inline void tagObsOutputFile(eckit::LocalConfiguration & obsConf,
                             const std::string & tag) {
  const std::string fileKey = "obsdataout.engine.obsfile";
  if (!obsConf.has(fileKey)) return;

  std::string fileName = obsConf.getString(fileKey);
  const std::size_t suffixPos = fileName.find_last_of('.');
  if (suffixPos == std::string::npos) {
    fileName += tag;
  } else {
    fileName.insert(suffixPos, tag);
  }
  obsConf.set(fileKey, fileName);
}

// -----------------------------------------------------------------------------
/// \brief Reject an obs space whose files are shared with another test.
///
/// \details
/// This function checks for conditions where problems could arise if the same test is run twice
/// only with different output tagging. (e.g. _osdf vs _obsgroup) because of shared input or output
/// files. If this function throws, the two tests should instead be split into two YAML files, one
/// for each container, so that the two runs do not collide.
///
/// \param obsConf an individual "obs space" configuration
/// \param envValue the IODA_TEST_CONTAINER value that triggered the tagging
inline void checkObsSpaceNotChained(const eckit::LocalConfiguration & obsConf,
                                    const std::string & envValue) {
  const std::string prefix = "IODA_TEST_CONTAINER=" + envValue + " cannot be used here: ";
  const std::string remedy = " Use a separate YAML file for this container instead.";

  const std::string inputKey = "obsdatain.engine.obsfile";
  if (obsConf.has(inputKey)) {
    std::string inputFile = obsConf.getString(inputKey);
    if (inputFile.rfind("./", 0) == 0) inputFile.erase(0, 2);
    if (inputFile.rfind("testoutput/", 0) == 0 || inputFile.rfind("testwork/", 0) == 0) {
      throw eckit::UserError(prefix + "this obs space reads another test's output (" +
                             inputFile + "), which is not renamed by output tagging." +
                             remedy, Here());
    }
  }

  // DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
  const std::string prepKey = "io pool.file preparation.output file";
  if (obsConf.has(prepKey)) {
    throw eckit::UserError(prefix + "this obs space prepares input files for another test (" +
                           obsConf.getString(prepKey) + "), which is not renamed by output "
                           "tagging." + remedy, Here());
  }
}

// -----------------------------------------------------------------------------
/// \brief Apply a test-wide obs data container default to an individual obs space config.
///
/// \details
/// This is the ioda-native counterpart to oops::detail::applyObsSpaceDefaults: it reads
/// the setting from the "observations" section of the test configuration, or from an
/// environment variable, so one YAML file can be registered as two ctests (one per
/// container) without duplication.
///
/// Precedence, highest first:
///   1. the obs space's own "use data frame container" setting
///   2. an "obs data container" key in the test YAML's "observations" section
///   3. the IODA_TEST_CONTAINER environment variable
///
/// When none of these is present this is a no-op and the obs space falls through to the
/// "use data frame container" parameter default. No ioda test should rely on that: every
/// obs space either states its container in the YAML, or is registered with
/// IODA_TEST_CONTAINER naming it. ioda_check_container_pins enforces this.
///
/// Only when the environment variable is what selected the container does this also
/// reject an obs space that shares files with another test, and tag the obs space's
/// output file name so the two runs do not collide. Only the OSDF run is tagged; the
/// ObsGroup run keeps the file names the YAML specifies. That asymmetry is deliberate,
/// so that a test whose container is pinned with IODA_TEST_CONTAINER=ObsGroup writes to
/// the same paths it wrote to when it took the container from the parameter default, and
/// the reference comparisons registered against those paths keep working.
///
/// TODO(someone): Remove this function, the IODA_TEST_CONTAINER environment variable and
/// oops::detail::applyObsSpaceDefaults once the migration to the OSDF container is
/// complete and the ObsGroup container has been retired.
///
/// \param topLevelConf the whole test configuration (not the "observations" section)
/// \param obsConf an individual "obs space" configuration, updated in place
inline void applyContainerDefault(const eckit::Configuration & topLevelConf,
                                  eckit::LocalConfiguration & obsConf) {
  // A setting on the individual obs space always takes precedence.
  if (obsConf.has("use data frame container")) return;

  std::string container;
  bool fromEnvironment = false;
  const bool haveSection = topLevelConf.isSubConfiguration("observations") &&
      topLevelConf.getSubConfiguration("observations").get("obs data container", container);
  if (!haveSection) {
    const char * envContainer = std::getenv("IODA_TEST_CONTAINER");
    if (envContainer == nullptr) return;
    container = envContainer;
    fromEnvironment = true;
  }

  std::string outputTag;
  if (container == "OSDF") {
    obsConf.set("use data frame container", true);
    // Only the OSDF run is tagged. The ObsGroup run is the incumbent and keeps the
    // output file names the YAML specifies, so the reference comparisons registered
    // against those names keep working when a test is pinned with IODA_TEST_CONTAINER.
    outputTag = "_osdf";
  } else if (container == "ObsGroup") {
    obsConf.set("use data frame container", false);
  } else {
    throw eckit::BadValue("Unknown 'obs data container': " + container +
                          ", expected 'ObsGroup' or 'OSDF'", Here());
  }

  if (fromEnvironment) {
    checkObsSpaceNotChained(obsConf, container);
    if (!outputTag.empty()) tagObsOutputFile(obsConf, outputTag);
  }
}

// -----------------------------------------------------------------------------
/// \brief Return the observer configurations of a test configuration.
///
/// \details
/// The test configuration must use the same "observations" layout as the applications,
/// with the observers nested in an "observers" list:
///
///   observations:
///     obs data container: OSDF   # optional, applies to every obs space
///     max io pool size: 4        # optional, applies to every obs space
///     observers:
///       - obs space: ...
///         test data: ...
///
/// A bare list of observers directly under "observations" is rejected.
///
/// The settings given in the "observations" section are folded into each observer's
/// "obs space" configuration (as oops::ObsSpaces does), followed by the test-wide container
/// default (see applyContainerDefault). Everything else in each observer configuration,
/// such as "test data", is returned unchanged.
///
/// \param topLevelConf the whole test configuration (not the "observations" section)
inline std::vector<eckit::LocalConfiguration> observerConfigs(
    const eckit::Configuration & topLevelConf) {
  if (!topLevelConf.isSubConfiguration("observations") ||
      !topLevelConf.getSubConfiguration("observations").has("observers")) {
    throw eckit::UserError("The test configuration must contain an 'observations' section "
                           "with the observers listed under 'observations.observers'", Here());
  }
  const eckit::LocalConfiguration section(topLevelConf, "observations");
  std::vector<eckit::LocalConfiguration> observers = section.getSubConfigurations("observers");
  for (eckit::LocalConfiguration & observer : observers) {
    eckit::LocalConfiguration obsSpaceConf(observer, "obs space");
    oops::detail::applyObsSpaceDefaults(section, obsSpaceConf);
    applyContainerDefault(topLevelConf, obsSpaceConf);
    observer.set("obs space", obsSpaceConf);
  }
  return observers;
}

}  // namespace test
}  // namespace ioda
