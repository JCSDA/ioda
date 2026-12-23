/*
 * (C) Copyright 2025 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "eckit/config/LocalConfiguration.h"
#include "eckit/testing/Test.h"

#include "ioda/containers/FrameMetadata.h"
#include "ioda/containers/FrameRows.h"
#include "ioda/core/ObsSourceStats.h"
#include "ioda/distribution/DistributionFactory.h"
#include "ioda/distribution/IdentityDistribution.h"
#include "ioda/ioPool/IoPoolParameters.h"
#include "ioda/reader/distribute/distributeObs.hpp"
#include "ioda/reader/ObsReader.hpp"
#include "ioda/test/containers/OsdfTestUtils.h"

#include "oops/mpi/mpi.h"
#include "oops/runs/Test.h"
#include "oops/test/TestEnvironment.h"
#include "oops/util/Logger.h"

namespace ioda {
namespace test {

void testCalculateDistribution() {
  int myMpiSize = oops::mpi::world().size();
  int myMpiRank = oops::mpi::world().rank();

  const auto &topLevelConf = ::test::TestEnvironment::config();

  std::string MyPath = "mpisize" + std::to_string(myMpiSize) +
                          ".rank" + std::to_string(myMpiRank);
  const eckit::LocalConfiguration configInputData =
    topLevelConf.getSubConfiguration("function inputs");
  const double tolerance = topLevelConf.getDouble("tolerance");

  // Create the input osdf frame to pass to distributeObs for this rank
  const std::vector<eckit::LocalConfiguration> configInputFrameData =
    configInputData.getSubConfigurations("column data." + MyPath);
  std::unique_ptr<osdf::IFrame> inOsdf = std::make_unique<osdf::FrameRows>();
  std::unique_ptr<osdf::IFrame> rememberOsdf = std::make_unique<osdf::FrameRows>();
  std::unique_ptr<osdf::IFrame> outOsdf = std::make_unique<osdf::FrameRows>();
  std::vector<std::string> inputColumnNames, rememberColumnNames;
  std::vector<std::string> inputColumnTypes, rememberColumnTypes;
  populateFrame(configInputFrameData, inOsdf, inputColumnNames, inputColumnTypes);
  populateFrame(configInputFrameData, rememberOsdf, rememberColumnNames, rememberColumnTypes);

  // Compare the two frames we just created to validate they're the same
  compareFrames(inOsdf, inputColumnNames, inputColumnTypes, rememberOsdf, rememberColumnNames,
                rememberColumnTypes, tolerance, false);

  // Create the other distributeObs function inputs
  // obsGroupVarList
  const std::vector<std::string> obsGroupVarList =
      configInputData.getStringVector("grouping variables");

  // osdfMetadata
  osdf::FrameMetadata osdfMetadata;

  // Record numbers set by distributeObs
  std::vector<std::size_t> outRecNums;

  // Distribution Parameters
  auto distParamsConfig = configInputData.getSubConfiguration("distribution");
  std::unique_ptr<DistributionParametersBase> distParams =
        DistributionFactory::createParameters(distParamsConfig.getString("name"));
  distParams->deserialize(distParamsConfig);

  std::shared_ptr<Distribution> inDist;  // gets created as nullptr
  std::shared_ptr<Distribution> outDist;
  std::unique_ptr<DistributionParametersBase> identityDistParams =
    createBaseDistributionParams("Identity");
  // Pass the Identity distribution parameters and expect it to throw an exception
  EXPECT_THROWS_AS(ioda::reader::distributeObs(*identityDistParams, oops::mpi::world(),
                                               obsGroupVarList,
                                               inDist,
                                               inOsdf,
                                               outDist,
                                               outOsdf,
                                               outRecNums,
                                               IoPool::kDefaultMaxBatchSize),
                   eckit::Exception);

  // Pass the same distribution pointer and expect it to throw an exception
  EXPECT_THROWS_AS(ioda::reader::distributeObs(*distParams, oops::mpi::world(),
                                               obsGroupVarList,
                                               inDist,
                                               inOsdf,
                                               inDist,
                                               outOsdf,
                                               outRecNums,
                                               IoPool::kDefaultMaxBatchSize),
                   eckit::Exception);

  // Pass the same OSDF container and expect it to throw an exception
  EXPECT_THROWS_AS(ioda::reader::distributeObs(*distParams, oops::mpi::world(),
                                               obsGroupVarList,
                                               inDist,
                                               inOsdf,
                                               outDist,
                                               inOsdf,
                                               outRecNums,
                                               IoPool::kDefaultMaxBatchSize),
                   eckit::Exception);

  // Call the distributeObs function, passing a null inDist, and expect it to throw an exception
  EXPECT_THROWS_AS(ioda::reader::distributeObs(*distParams, oops::mpi::world(),
                                               obsGroupVarList,
                                               inDist,
                                               inOsdf,
                                               outDist,
                                               outOsdf,
                                               outRecNums,
                                               IoPool::kDefaultMaxBatchSize),
                   eckit::Exception);

  // Now create inDist as IdentityDistribution and call the function again
  inDist = std::make_unique<IdentityDistribution>(oops::mpi::world(),
                                                  IdentityDistribution::Parameters_{});
  inDist->setNumberLocations(inOsdf->numRows());

  // Call the function correctly, using the overload that preserves the inputs
  ioda::reader::distributeObs(*distParams, oops::mpi::world(),
                             obsGroupVarList,
                             inDist,
                             inOsdf,
                             outDist,
                             outOsdf,
                             outRecNums,
                             IoPool::kDefaultMaxBatchSize);

  // Make sure the input distribution and osdf were not modified
  EXPECT(inDist->name() == "Identity");
  compareFrames(inOsdf, inputColumnNames, inputColumnTypes, rememberOsdf, rememberColumnNames,
                rememberColumnTypes, tolerance, false);

  // Create the reference osdf frame for this rank to compare results
  const eckit::LocalConfiguration configExpectedResults =
    topLevelConf.getSubConfiguration("expected results." + MyPath);
  const std::vector<eckit::LocalConfiguration> configRefFrameData =
    configExpectedResults.getSubConfigurations("expected local data");
  std::unique_ptr<osdf::IFrame> refOutOsdf = std::make_unique<osdf::FrameRows>();
  std::vector<std::string> refColumnNames;
  std::vector<std::string> refColumnTypes;
  populateFrame(configRefFrameData, refOutOsdf, refColumnNames, refColumnTypes);

  // Compare the output osdf frame to the reference osdf frame
  compareFrames(outOsdf, inputColumnNames, inputColumnTypes, refOutOsdf, refColumnNames,
                refColumnTypes, tolerance, false);

  std::vector<std::size_t> expectedLocalLocIndices, expectedLocalRecNums;
  std::size_t expectedLocalNlocs, expectedLocalNrecs;
  expectedLocalLocIndices = configExpectedResults.getUnsignedVector("local loc indices");
  expectedLocalRecNums = configExpectedResults.getUnsignedVector("local record numbers");
  expectedLocalNlocs = configExpectedResults.getUnsigned("local num locations");
  expectedLocalNrecs = configExpectedResults.getUnsigned("local num records");

  // The obs source stats set from the output frame and record numbers. sourceNlocs
  // describes the obs source as a whole, so it is left alone.
  ioda::ObsSourceStats outObsSourceStats;
  outObsSourceStats.sourceNlocs = 14;
  ioda::reader::setLocalSourceStats(*outOsdf, outRecNums, outObsSourceStats);
  EXPECT(outObsSourceStats.sourceNlocs == 14);
  EXPECT(outObsSourceStats.locIndices == expectedLocalLocIndices);
  EXPECT(outObsSourceStats.recNums == expectedLocalRecNums);
  EXPECT(outObsSourceStats.nlocs == expectedLocalNlocs);
  EXPECT(outObsSourceStats.nrecs == expectedLocalNrecs);
  EXPECT(outDist->name() == distParams->name.value());

  // Now call the function using the overload that overwrites the inputs
  std::vector<std::size_t> inOutRecNums;
  ioda::reader::distributeObs(*distParams, oops::mpi::world(),
                             obsGroupVarList,
                             inDist,
                             inOsdf,
                             inOutRecNums,
                             IoPool::kDefaultMaxBatchSize);

  // Make sure the input distribution and osdf were modified
  compareFrames(inOsdf, inputColumnNames, inputColumnTypes, refOutOsdf, refColumnNames,
                refColumnTypes, tolerance, false);
  EXPECT(inOutRecNums == expectedLocalRecNums);
  EXPECT(inDist->name() == distParams->name.value());
}

// -----------------------------------------------------------------------------
// distributeObs runs a collective MPI operation once per column, so it must refuse an input
// whose schema differs across ranks before moving anything. The schema check itself is tested in
// OsdfCheckSchema.h.
void testSchemaMismatchStopsDistribution() {
  const eckit::mpi::Comm & comm = oops::mpi::world();
  if (skipOnSingleTask(comm, "testSchemaMismatchStopsDistribution")) {
    return;
  }
  // Only rank 0 holds locations; the last rank holds two columns of different types in
  // swapped order.
  std::vector<std::pair<std::string, osdf::consts::eDataTypes>> schema = {
    {"MetaData/latitude", osdf::consts::eFloat},
    {"MetaData/longitude", osdf::consts::eFloat},
    {"DiagnosticFlags/flag", osdf::consts::eChar},
    {"DerivedModelValue/var1", osdf::consts::eFloat}};
  if (comm.rank() == comm.size() - 1) {
    std::swap(schema[2], schema[3]);
  }
  const std::size_t numRows = (comm.rank() == 0) ? 3 : 0;
  std::unique_ptr<osdf::IFrame> frame = createSchemaFrame<osdf::FrameRows>(schema, numRows);

  std::unique_ptr<DistributionParametersBase> distParams =
    createBaseDistributionParams("RoundRobin");
  std::shared_ptr<Distribution> inDist =
    std::make_shared<IdentityDistribution>(comm, IdentityDistribution::Parameters_{});
  inDist->setNumberLocations(frame->numRows());
  std::shared_ptr<Distribution> outDist;
  std::unique_ptr<osdf::IFrame> outFrame = std::make_unique<osdf::FrameRows>();
  std::vector<std::size_t> outRecNums;
  EXPECT_THROWS_AS(ioda::reader::distributeObs(*distParams, comm, {}, inDist, frame,
                                               outDist, outFrame, outRecNums,
                                               IoPool::kDefaultMaxBatchSize),
                   eckit::BadValue);
}

// -----------------------------------------------------------------------------
class DistributeObs : public oops::Test {
 public:
  DistributeObs() {}
  virtual ~DistributeObs() {}

 private:
  std::string testid() const override {return "test::DistributeObs";}

  void register_tests() const override {
    std::vector<eckit::testing::Test>& ts = eckit::testing::specification();

    ts.emplace_back(CASE("ioda/DistributeObs/testCalculateDistribution")
      { testCalculateDistribution(); });
    ts.emplace_back(CASE("ioda/DistributeObs/testSchemaMismatchStopsDistribution")
      { testSchemaMismatchStopsDistribution(); });
  }

  void clear() const override {}
};

// -----------------------------------------------------------------------------

}  // namespace test
}  // namespace ioda

