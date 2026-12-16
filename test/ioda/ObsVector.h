/*
 * (C) Copyright 2009-2016 ECMWF.
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 * In applying this licence, ECMWF does not waive the privileges and immunities
 * granted to it by virtue of its status as an intergovernmental organisation nor
 * does it submit to any jurisdiction.
 */

#ifndef TEST_IODA_OBSVECTOR_H_
#define TEST_IODA_OBSVECTOR_H_

#include <algorithm>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

#include <boost/shared_ptr.hpp>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "eckit/config/LocalConfiguration.h"
#include "eckit/testing/Test.h"

#include "oops/mpi/mpi.h"
#include "oops/runs/Test.h"
#include "oops/test/TestEnvironment.h"
#include "oops/util/dot_product.h"
#include "oops/util/Logger.h"

#include "ioda/distribution/Distribution.h"
#include "ioda/distribution/DistributionUtils.h"
#include "ioda/IodaTrait.h"
#include "ioda/ObsSpace.h"
#include "ioda/ObsVector.h"
#include "IodaTestUtils.h"

namespace ioda {
namespace test {

// -----------------------------------------------------------------------------

class ObsVecTestFixture : private boost::noncopyable {
  typedef ioda::ObsSpace ObsSpace_;

 public:
  static std::vector<boost::shared_ptr<ObsSpace_> > & obspace() {return getInstance().ospaces_;}

  static void cleanup() {
    auto &spaces = getInstance().ospaces_;
    for (auto &space : spaces) {
      space->save();
      space.reset();
    }
  }

 private:
  static ObsVecTestFixture& getInstance() {
    static ObsVecTestFixture theObsVecTestFixture;
    return theObsVecTestFixture;
  }

  ObsVecTestFixture(): ospaces_() {
    const util::TimeWindow timeWindow
      (::test::TestEnvironment::config().getSubConfiguration("time window"));

    std::vector<eckit::LocalConfiguration> conf;
    ::test::TestEnvironment::config().get("observations", conf);

    for (std::size_t jj = 0; jj < conf.size(); ++jj) {
      eckit::LocalConfiguration obsconf(conf[jj], "obs space");
      applyContainerDefault(::test::TestEnvironment::config(), obsconf);
      boost::shared_ptr<ObsSpace_> tmp(new ObsSpace_(obsconf, oops::mpi::world(),
                                                     timeWindow, oops::mpi::myself()));
      ospaces_.push_back(tmp);
    }
  }

  ~ObsVecTestFixture() {}

  std::vector<boost::shared_ptr<ObsSpace_> > ospaces_;
};

// -----------------------------------------------------------------------------

void testConstructor() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    std::unique_ptr<ObsVector_> ov(new ObsVector_(*Test_::obspace()[jj]));
    EXPECT(ov.get());

    ov.reset();
    EXPECT(!ov.get());
  }
}

// -----------------------------------------------------------------------------

void testCopyConstructor() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    std::unique_ptr<ObsVector_> ov(new ObsVector_(*Test_::obspace()[jj]));

    std::unique_ptr<ObsVector_> other(new ObsVector_(*ov));
    EXPECT(other.get());

    other.reset();
    EXPECT(!other.get());

    EXPECT(ov.get());
  }
}

// -----------------------------------------------------------------------------

void testNotZero() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;
  const double zero = 0.0;

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    ObsVector_ ov(*Test_::obspace()[jj]);

    ov.random();

    const double ovov2 = dot_product(ov, ov);
    EXPECT(ovov2 > zero);

    ov.zero();

    const double zz = dot_product(ov, ov);
    EXPECT(zz == zero);
  }
}

// -----------------------------------------------------------------------------

void testRead() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  std::vector<eckit::LocalConfiguration> conf;
  ::test::TestEnvironment::config().get("observations", conf);

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    ioda::ObsSpace * Odb = Test_::obspace()[jj].get();

    // Grab the expected RMS value and tolerance from the obsdb_ configuration.
    // Grab the obs space and test data configurations
    eckit::LocalConfiguration testConfig;
    conf[jj].get("test data", testConfig);
    double ExpectedRms = testConfig.getDouble("rms ref");
    double Tol = testConfig.getDouble("tolerance");

    // Read in a vector and check contents with norm function.
    std::unique_ptr<ObsVector_> ov(new ObsVector_(*Odb, "ObsValue"));
    double Rms = ov->rms();

    EXPECT(oops::is_close(Rms, ExpectedRms, Tol));
  }
}

// -----------------------------------------------------------------------------

void testSave() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  ioda::ObsSpace * Odb;
  double Rms;
  double ExpectedRms;

  std::vector<eckit::LocalConfiguration> conf;
  ::test::TestEnvironment::config().get("observations", conf);

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    Odb = Test_::obspace()[jj].get();

    // Read in a vector and save the rms value. Then write the vector into a
    // test group, read it out of the test group and compare the rms of the
    // vector read out of the test group with that of the original.
    std::unique_ptr<ObsVector_> ov_orig(new ObsVector_(*Odb, "ObsValue"));
    ExpectedRms = ov_orig->rms();

    ov_orig->save("ObsTest");

    std::unique_ptr<ObsVector_> ov_test(new ObsVector_(*Odb, "ObsTest"));
    Rms = ov_test->rms();

    EXPECT(oops::is_close(Rms, ExpectedRms, 1.0e-12));
  }
}

// -----------------------------------------------------------------------------
/// \brief tests ObsVector::axpy methods
/// \details Tests the following for a random vector vec1:
/// 1. Calling ObsVector::axpy with a single number (2.0) returns the same result
///    as calling it with a vector of 2.0
/// 2. Calling ObsVector::axpy with vectors of coefficients that differ across
///    variables gives reasonable result. axpy is called twice, the coefficients
///    between the two different calls add to 2.0.
void testAxpy() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    ioda::ObsSpace & obspace = *Test_::obspace()[jj];
    const std::size_t nrecs = obspace.nrecs();
    ObsVector_ vec1(obspace);
    vec1.random();

    // call axpy with coefficient 2.0 in three different ways
    ObsVector_ vec2(vec1);
    vec2.axpy(2.0, vec1);
    ObsVector_ vec3(vec1);
    std::vector<double> beta_a(obspace.assimvariables().size(), 2.0);
    vec3.axpy(beta_a, vec1);
    ObsVector_ vec4(vec1);
    std::vector<double> beta_b(nrecs * obspace.assimvariables().size(), 2.0);
    vec4.axpy_byrecord(beta_b, vec1);
    oops::Log::info() << "Testing ObsVector::axpy" << std::endl;
    oops::Log::info() << "x = " << vec1 << std::endl;
    oops::Log::info() << "x.axpy(2, x) = " << vec2 << std::endl;
    oops::Log::info() << "x.axpy(vector of 2, x) = " << vec3 << std::endl;
    EXPECT(oops::is_close(vec2.rms(), vec3.rms(), 1.0e-8));
    oops::Log::info() << "x.axpy_byrecord(vector of 2, x) = " << vec4 << std::endl;
    EXPECT(oops::is_close(vec2.rms(), vec4.rms(), 1.0e-8));

    // call axpy with vector of different values
    std::vector<double> beta1(obspace.assimvariables().size());
    std::vector<double> beta2(obspace.assimvariables().size());
    for (size_t jj = 0; jj < beta1.size(); ++jj) {
      beta1[jj] = static_cast<double>(jj)/beta1.size();
      beta2[jj] = 2.0 - beta1[jj];
    }
    oops::Log::info() << "beta1 = " << beta1 << ", beta2 = " << beta2 << std::endl;
    ObsVector_ vec5(vec1);
    vec5.axpy(beta1, vec1);
    oops::Log::info() << "x.axpy(beta1, x) = " << vec5 << std::endl;
    vec5.axpy(beta2, vec1);
    oops::Log::info() << "x.axpy(beta2, x) = " << vec5 << std::endl;
    EXPECT(oops::is_close(vec5.rms(), vec3.rms(), 1.0e-8));

    std::vector<double> beta1_rec(nrecs * obspace.assimvariables().size());
    std::vector<double> beta2_rec(nrecs * obspace.assimvariables().size());
    for (size_t jj = 0; jj < beta1_rec.size(); ++jj) {
      beta1_rec[jj] = static_cast<double>(jj)/beta1_rec.size();
      beta2_rec[jj] = 2.0 - beta1_rec[jj];
    }
    oops::Log::info() << "beta1 = " << beta1_rec << ", beta2 = " << beta2_rec << std::endl;
    ObsVector_ vec6(vec1);
    vec6.axpy_byrecord(beta1_rec, vec1);
    oops::Log::info() << "x.axpy_byrecord(beta1, x) = " << vec6 << std::endl;
    vec6.axpy_byrecord(beta2_rec, vec1);
    oops::Log::info() << "x.axpy_byrecord(beta2, x) = " << vec6 << std::endl;
    EXPECT(oops::is_close(vec6.rms(), vec4.rms(), 1.0e-8));
  }
}

/// \brief tests ObsVector::dot_product methods
/// \details Tests the following for a random vector vec1:
/// 1. Calling ObsVector::dot_product and calling both versions of
///    ObsVector::multivar_dot_product_with are consistent.
void testDotProduct() {
  typedef ObsVecTestFixture Test_;
  typedef ioda::ObsVector  ObsVector_;

  for (std::size_t jj = 0; jj < Test_::obspace().size(); ++jj) {
    ioda::ObsSpace & obspace = *Test_::obspace()[jj];
    const std::size_t nrecs = obspace.nrecs();
    ObsVector_ vec1(obspace);
    vec1.random();
    ObsVector_ vec2(obspace);
    vec2.random();
    oops::Log::info() << "Random vector 1: " << vec1 << std::endl;
    oops::Log::info() << "Random vector 2: " << vec2 << std::endl;
    // throw in some missing values
    const size_t nvars = vec1.nvars();
    const size_t nlocs = vec1.nlocs();
    const double missing = util::missingValue<double>();
    for (size_t jloc = 0; jloc + 1 < nlocs; jloc+=5) {
      vec1[jloc*nvars] = missing;
      vec2[(jloc+1)*nvars] = missing;
    }
    oops::Log::info() << "Random vector 1 with missing values: " << vec1 << std::endl;
    oops::Log::info() << "Random vector 2 with missing values: " << vec2 << std::endl;

    double dp1 = vec1.dot_product_with(vec2);
    std::vector<double> dp2 = vec1.multivar_dot_product_with(vec2);
    std::vector<double> dp3 = vec1.multivarrec_dot_product_with(vec2);

    oops::Log::info() << "Testing ObsVector::dot_product" << std::endl;
    oops::Log::info() << "x1 = " << vec1 << std::endl;
    oops::Log::info() << "x2 = " << vec2 << std::endl;
    oops::Log::info() << "x1.dot_product_with(x2) = " << dp1 << std::endl;
    oops::Log::info() << "x1.multivar_dot_product_with(x2) = " << dp2 << std::endl;
    oops::Log::info() << "x1.multivarrec_dot_product_with(x2) = " << dp3 << std::endl;

    // test that size of vector returned by multivar dot product is correct
    EXPECT_EQUAL(dp2.size(), vec1.nvars());
    EXPECT_EQUAL(dp3.size(), nrecs * vec1.nvars());
    // test that dot products are consistent (sum of all elements in multivar one
    // is the same as the scalar one)
    EXPECT(oops::is_close(dp1, std::accumulate(dp2.begin(), dp2.end(), 0.0), 1.0e-12));
    // Check each variable against a scalar dot product.
    for (size_t jvar = 0; jvar < nvars; ++jvar) {
      std::vector<double> x1(nlocs);
      std::vector<double> x2(nlocs);
      for (size_t jloc = 0; jloc < nlocs; ++jloc) {
        x1[jloc] = vec1[jvar + jloc * nvars];
        x2[jloc] = vec2[jvar + jloc * nvars];
      }
      const double ref = ioda::dotProduct(*obspace.distribution(), 1, x1, x2);
      EXPECT(oops::is_close(ref, dp2[jvar], 1.0e-12));
    }
    // accumulate dot product across all tasks, since different tasks contain
    // dot products for different records
    double dp3_sum = std::accumulate(dp3.begin(), dp3.end(), 0.0);
    obspace.comm().allReduceInPlace(dp3_sum, eckit::mpi::sum());
    EXPECT(oops::is_close(dp1, dp3_sum, 1.0e-12));
  }
}

// -----------------------------------------------------------------------------

void testDistributedMath() {
  typedef ioda::ObsVector  ObsVector_;
  typedef ioda::ObsSpace ObsSpace_;
  typedef std::vector< std::shared_ptr< ObsVector_> > ObsVectors_;

  // Some of the ObsVector math routines require global communications,
  // and so are performed differently for different distributions. But the
  // answers should always be the same regardless of distribution.

  // get the list of distributions to test with
  std::vector<std::string> dist_names =
    ::test::TestEnvironment::config().getStringVector("distributions");
  for (std::size_t ii = 0; ii < dist_names.size(); ++ii) {
    oops::Log::debug() << "using distribution: " << dist_names[ii] << std::endl;
  }

  // Get some config information that is the same regardless of distribution
  const util::TimeWindow timeWindow
    (::test::TestEnvironment::config().getSubConfiguration("time window"));
  std::vector<eckit::LocalConfiguration> conf;
  ::test::TestEnvironment::config().get("observations", conf);

  // for each distribution, create the set of obs vectors
  std::vector< ObsVectors_ > dist_obsvecs;
  std::vector< std::shared_ptr<ObsSpace_> > dist_obsdbs;
  for (std::size_t dd = 0; dd < dist_names.size(); ++dd) {
    ObsVectors_ obsvecs;
    for (std::size_t jj = 0; jj < conf.size(); ++jj) {
       // We want to cycle through the set of distributions that are specified
       // in the list with the keyword "distributions" in the YAML. The test fixture
       // has already constructed all of the obs spaces listed in the YAML, and we
       // are repeating that action inside this loop. In other words, we are doubling
       // up the obs space objects that a specified in the YAML.
       //
       // This is okay unless the YAML has specified an output file anywhere. The issue
       // is that the output file is written during the destructor and the HDF library
       // (unfortunately) tends to keep file descriptors open until the process terminates.
       // Therefore it is possible for the file writes to collide, causing the test to
       // crash, if the obs space created here is writing to the same file as the
       // corresponding obs space in the test fixture.
       //
       // The fix is to tag on the name of the distribution on the output file name here
       // to prevent the collision. The collision avoidance is absolutely guaranteed, but
       // we can do it in a way that is unlikely to collide with any other output file
       // names in the YAML. Note that this also prevents clobbering any output files
       // specfied in the YAML.
       eckit::LocalConfiguration obsconf(conf[jj], "obs space");
       applyContainerDefault(::test::TestEnvironment::config(), obsconf);
       obsconf.set("distribution.name", dist_names[dd]);
       // "halo size" is a required parameter and needs to be set if Halo distribution is used
       if (dist_names[dd] == "Halo") { obsconf.set("distribution.halo size", 0); }
       if (obsconf.has("obsdataout.obsfile")) {
           std::string fileName = obsconf.getString("obsdataout.obsfile");
           std::string fileTag = std::string("_Dist_") + dist_names[dd];
           std::size_t pos = fileName.find_last_of(".");
           if (pos != std::string::npos) {
               // have a suffix on the file name, insert tag before the suffix
               fileName.insert(pos, fileTag);
           } else {
               // do not have a suffix on the file name, append tag to end of file name
               fileName += fileTag;
           }
           obsconf.set("obsdataout.obsfile", fileName);
       }

       // Instantiate the obs space with the distribution we are testing
       std::shared_ptr<ObsSpace_> obsdb(new ObsSpace(obsconf, oops::mpi::world(),
                                                     timeWindow, oops::mpi::myself()));
       std::shared_ptr<ObsVector_> obsvec(new ObsVector_(*obsdb, "ObsValue"));
       oops::Log::debug() << dist_names[dd] << ": " << *obsvec << std::endl;
       dist_obsdbs.push_back(obsdb);
       obsvecs.push_back(obsvec);
    }
    dist_obsvecs.push_back(obsvecs);
  }

  // For each ObsVector make sure the math is the same regardless of distribution.
  // Test rms(), nobs(), dot_product_with()
  for (std::size_t ii = 0; ii < conf.size(); ++ii) {
    // get the values for the first distribution
    int nobs = dist_obsvecs[0][ii]->nobs();
    double rms = dist_obsvecs[0][ii]->rms();
    double dot = dist_obsvecs[0][ii]->dot_product_with(*dist_obsvecs[0][ii]);

    // make sure the values are the same for all the other distributions
    for (std::size_t jj = 1; jj < dist_obsvecs.size(); ++jj) {
      int nobs2 = dist_obsvecs[jj][ii]->nobs();
      double rms2 = dist_obsvecs[jj][ii]->rms();
      double dot2 = dist_obsvecs[jj][ii]->dot_product_with(*dist_obsvecs[jj][ii]);

      EXPECT(nobs == nobs2);
      EXPECT(oops::is_close(rms, rms2, 1.0e-12));
      EXPECT(oops::is_close(dot, dot2, 1.0e-12));
    }
  }
}


// -----------------------------------------------------------------------------
/// \brief tests ObsVector::random method with different MPI distributions
/// \details for distributions where all obs are on all PEs, verifies that the same
/// perturbations are found on all PEs. For distributions where this is not the case,
/// checks that the sequence of perturbations on each PE is unique
void testRandom() {
  typedef ioda::ObsVector  ObsVector_;
  typedef ioda::ObsSpace  ObsSpace_;

  // get the list of distributions to test with
  std::vector<std::string> dist_names =
    ::test::TestEnvironment::config().getStringVector("distributions");
  for (std::size_t ii = 0; ii < dist_names.size(); ++ii) {
    oops::Log::debug() << "using distribution: " << dist_names[ii] << std::endl;
  }

  // Get some config information that is the same regardless of distribution
  const util::TimeWindow timeWindow
    (::test::TestEnvironment::config().getSubConfiguration("time window"));

  std::vector<eckit::LocalConfiguration> conf;
  ::test::TestEnvironment::config().get("observations", conf);

  // for each distribution, create the set of obs vectors
  for (std::size_t dd = 0; dd < dist_names.size(); ++dd) {
    for (std::size_t jj = 0; jj < conf.size(); ++jj) {
      eckit::LocalConfiguration obsconf(conf[jj], "obs space");
      applyContainerDefault(::test::TestEnvironment::config(), obsconf);
      obsconf.set("distribution.name", dist_names[dd]);
      // "halo size" is a required parameter and needs to be set if Halo distribution is used
      // "radius" is defined to be smaller than the default value so not all obs are on all PEs
      if (dist_names[dd] == "Halo") {
        obsconf.set("distribution.halo size", 0);
        obsconf.set("distribution.radius", 5000000.0);
      }
      if (obsconf.has("obsdataout.obsfile")) {
        std::string fileName = obsconf.getString("obsdataout.obsfile");
        std::string fileTag = std::string("_Dist_") + dist_names[dd];
        std::size_t pos = fileName.find_last_of(".");
        if (pos != std::string::npos) {
          // have a suffix on the file name, insert tag before the suffix
          fileName.insert(pos, fileTag);
         } else {
            // do not have a suffix on the file name, append tag to end of file name
            fileName += fileTag;
         }
        obsconf.set("obsdataout.obsfile", fileName);
      }

      // Instantiate the obs space with the distribution we are testing
      ObsSpace_ obsdb(obsconf, oops::mpi::world(), timeWindow, oops::mpi::myself());
      ObsVector_ ov(obsdb);

      ov.random();

      bool myChecksPass = true;
      for (std::size_t jrank = 0; jrank < ov.space().comm().size(); ++jrank) {
        std::vector<double> pertvec = ov.data();
        std::sort(pertvec.begin(), pertvec.end());
        std::size_t jsize = ov.size();
        ov.space().comm().broadcast(jsize, jrank);
        std::vector<double> refvec(jsize);
        if (ov.space().comm().rank() == jrank) {
          refvec = pertvec;
        }
        ov.space().comm().broadcast(refvec, jrank);
        if (ov.space().distribution()->isIdentity() || ov.space().comm().rank() == jrank) {
            myChecksPass = myChecksPass && (pertvec == refvec);
        } else {
            // Don't do this check if both pertvec and refvec are empty. This situation
            // can occur if two ranks get zero obs in their obs spaces, and this check
            // will fail since the two empty vectors will match.
            if (!pertvec.empty() || !refvec.empty()) {
                myChecksPass = myChecksPass && (pertvec != refvec);
            }
        }
      }
      EXPECT(myChecksPass);
    }
  }
}

// -----------------------------------------------------------------------------

class ObsVector : public oops::Test {
 public:
  ObsVector() {}
  virtual ~ObsVector() {}

 private:
  std::string testid() const override {return "test::ObsVector<ioda::IodaTrait>";}

  void register_tests() const override {
    std::vector<eckit::testing::Test>& ts = eckit::testing::specification();

     ts.emplace_back(CASE("ioda/ObsVector/testConstructor")
      { testConstructor(); });
     ts.emplace_back(CASE("ioda/ObsVector/testCopyConstructor")
      { testCopyConstructor(); });
     ts.emplace_back(CASE("ioda/ObsVector/testNotZero")
      { testNotZero(); });
     ts.emplace_back(CASE("ioda/ObsVector/testRead")
      { testRead(); });
     ts.emplace_back(CASE("ioda/ObsVector/testSave")
      { testSave(); });
     ts.emplace_back(CASE("ioda/ObsVector/testAxpy")
      { testAxpy(); });
     ts.emplace_back(CASE("ioda/ObsVector/testDotProduct")
      { testDotProduct(); });
     ts.emplace_back(CASE("ioda/ObsVector/testDistributedMath")
      { testDistributedMath(); });
     ts.emplace_back(CASE("ioda/ObsVector/testRandom")
      { testRandom(); });
  }

  void clear() const override {
    typedef ObsVecTestFixture Test_;
    Test_::cleanup();
  }
};

// =============================================================================

}  // namespace test
}  // namespace ioda

#endif  // TEST_IODA_OBSVECTOR_H_
