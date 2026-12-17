/*
 * (C) Crown copyright 2026, Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#pragma once

#include <limits>
#include <string>
#include <vector>

#define ECKIT_TESTING_SELF_REGISTER_CASES 0

#include "ioda/containers/ColumnMetadata.h"
#include "ioda/containers/FrameUtils.h"
#include "oops/runs/Test.h"

namespace ioda {
namespace test {

void testGetColumnMetadata() {
  const std::int32_t numMetadatum = 3;

  std::array<std::string, numMetadatum> names = {"name", "longname", "longername"};
  std::array<std::string, numMetadatum> units = {"K", "m", "ms-2"};
  std::array<osdf::consts::eDataTypes, numMetadatum> types
    = {osdf::consts::eString, osdf::consts::eInt, osdf::consts::eInt};
  std::array<osdf::consts::ePermissions, numMetadatum> permissions
    = {osdf::consts::eReadWrite, osdf::consts::eReadWrite, osdf::consts::eReadOnly};

  osdf::ColumnMetadata newColumnMetadata;

  for (int32_t index = 0; index < numMetadatum; ++index) {
    osdf::ColumnMetadatum newColumnMetadatum(
      names[index], units[index], types[index], permissions[index]);
    newColumnMetadata.add(newColumnMetadatum);
  }

  EXPECT_EQUAL(newColumnMetadata.getSizeCols(), numMetadatum);

  // returns -1 as metadata does not correspond to a frame with rows
  EXPECT_EQUAL(newColumnMetadata.getMaxId(), -1);

  for (int32_t index = 0; index < numMetadatum; ++index) {
    EXPECT_EQUAL(newColumnMetadata.getName(index), names[index]);
    EXPECT_EQUAL(newColumnMetadata.getUnit(index), units[index]);
    EXPECT_EQUAL(newColumnMetadata.getType(index), types[index]);
    EXPECT_EQUAL(newColumnMetadata.getPermission(index), permissions[index]);
    EXPECT_EQUAL(newColumnMetadata.getIndex(names[index]), index);
  }

  // Print widths are never narrower than the column names, and widen to fit the values.
  std::vector<std::size_t> valueWidths(numMetadatum, 0);
  valueWidths[0] = newColumnMetadata.getName(0).size() + 2;
  std::vector<std::int32_t> printWidths = newColumnMetadata.getPrintWidths(valueWidths);
  EXPECT_EQUAL(printWidths[0], static_cast<std::int32_t>(newColumnMetadata.getName(0).size()) + 2);
  EXPECT_EQUAL(printWidths[1], static_cast<std::int32_t>(newColumnMetadata.getName(1).size()));
  EXPECT_EQUAL(printWidths[2], static_cast<std::int32_t>(newColumnMetadata.getName(2).size()));

  // Widths too large for the width type are clamped rather than wrapped
  valueWidths[0] = static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()) + 10;
  EXPECT_EQUAL(newColumnMetadata.getPrintWidths(valueWidths)[0],
               std::numeric_limits<std::int32_t>::max());

  EXPECT_THROWS_AS(newColumnMetadata.getPrintWidths({}), eckit::BadParameter);

  // Should be able to overwrite column unit
  newColumnMetadata.updateColumnUnit(0, "Celsius");
  EXPECT_EQUAL(newColumnMetadata.getUnit(0), "Celsius");

  // Setting unit of readOnly column should fail
  EXPECT_THROWS_AS(newColumnMetadata.updateColumnUnit(2, "m"), eckit::BadValue);
}

// -----------------------------------------------------------------------------
class OsdfGetColumnMetadata : public oops::Test {
 public:
  OsdfGetColumnMetadata() {}
  virtual ~OsdfGetColumnMetadata() {}

 private:
  std::string testid() const override { return "test::OsdfGetColumnMetadata"; }

  void register_tests() const override {
    std::vector<eckit::testing::Test>& ts = eckit::testing::specification();

    ts.emplace_back(CASE("ioda/OsdfColumnMetadata/testGetColumnMetadata") {
      testGetColumnMetadata();
    });
  }

  void clear() const override {}
};

// -----------------------------------------------------------------------------

}  // namespace test
}  // namespace ioda
