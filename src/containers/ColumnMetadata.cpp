/*
 * (C) Crown copyright 2024, Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#include "ioda/containers/ColumnMetadata.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "eckit/exception/Exceptions.h"
#include "eckit/serialisation/ResizableMemoryStream.h"
#include "ioda/containers/ColumnMetadatum.h"
#include "ioda/containers/Constants.h"
#include "oops/util/Logger.h"

osdf::ColumnMetadata::ColumnMetadata(): maxId_(-1) {}

const bool osdf::ColumnMetadata::exists(const std::string& name) const {
  auto it = columnLookup_.find(name);
  if (it != columnLookup_.end()) {
    return true;
  } else {
    return false;
  }
}

const std::int32_t osdf::ColumnMetadata::add(const ColumnMetadatum col) {
  if (exists(col.getName())) {
    const std::string errMsg = std::string("ERROR: Cannot add column named \"") + col.getName() +
          std::string("\" to ColumnMetadata because a column with that name already exists.");
    throw eckit::BadParameter(errMsg, Here());
  }
  const std::int32_t index = static_cast<std::int32_t>(columnMetadata_.size());
  columnLookup_.insert({col.getName(), index});
  columnMetadata_.push_back(col);
  return index;
}

const std::int32_t osdf::ColumnMetadata::add(const std::vector<ColumnMetadatum> columnMetadatums) {
  std::int32_t index = static_cast<std::int32_t>(columnMetadata_.size());
  for (const ColumnMetadatum& columnMetadatum : columnMetadatums) {
    index = add(columnMetadatum);
  }
  return index;
}

const std::vector<osdf::ColumnMetadatum>& osdf::ColumnMetadata::get() const {
  return columnMetadata_;
}

std::vector<std::string> osdf::ColumnMetadata::columnNames() const {
  std::vector<std::string> names;
  names.reserve(columnMetadata_.size());
  for (const ColumnMetadatum& columnMetadatum : columnMetadata_) {
    names.push_back(columnMetadatum.getName());
  }
  return names;
}

const osdf::ColumnMetadatum& osdf::ColumnMetadata::get(const std::int32_t columnIndex) const {
  return columnMetadata_.at(static_cast<std::size_t>(columnIndex));
}

void osdf::ColumnMetadata::resetMaxId() {
  maxId_ = -1;
}

void osdf::ColumnMetadata::updateMaxId(const std::int64_t id) {
  if (id > maxId_) {
    maxId_ = id;
  }
}

void osdf::ColumnMetadata::updateColumnUnit(const std::int32_t index,
                                            const std::string& valueUnit) {
  columnMetadata_.at(static_cast<std::size_t>(index)).setUnit(valueUnit);
}

void osdf::ColumnMetadata::remove(const std::int32_t index) {
  // In the case where index is not at the end of columnMetada_, the
  // indices past index will decrease by 1, and these indices need
  // to be updated in columnLookup_.
  // Remove the name corresponding to index first in columnLookup_,
  // then remove the entry corresponding to index in columnMetada_.
  auto it = std::next(columnMetadata_.begin(), index);
  columnLookup_.erase(it->getName());
  auto itNext = columnMetadata_.erase(it);

  // Update the index values in columnLookup_ for the remaining columns
  // names in columnMetadata_. At this point:
  //   1. itNext points to the next element in columnMetadata_ and if we
  //      just erased the last element in columnMetadata_ itNext will be equal
  //      to columnMetadata_.end().
  //   2. index holds the next available value for columnLookup_
  std::int32_t newIndex = index;
  for (; itNext != columnMetadata_.end(); ++itNext) {
    columnLookup_.at(itNext->getName()) = newIndex;
    ++newIndex;
  }
}

/// \brief Function to check whether ColumnMetadata of two OSDFs are compatible.
/// ColumnMetadata are considered compatible if they contain the same names and datatypes.
/// If the ColumnMetadata are not compatible this function throws an exception describing
/// where the discrepancy occurs (name, unit, type).
/// Permissions are compared in a separate function as there are scenarios (e.g. appending)
/// where the above quantities must match, but permissions may not.
void osdf::ColumnMetadata::validateColumnMetadata(
  const osdf::ColumnMetadata& srcColumnMetadata) const {
  const std::int32_t numParams = this->getSizeCols();
  if (srcColumnMetadata.getSizeCols() != numParams) {
    const std::string errMsg = std::string("ERROR: Number of columns in the srcColumnMetadata (")
                               + std::to_string(srcColumnMetadata.getSizeCols())
                               + std::string(") does not match current ColumnMetadata (")
                               + std::to_string(numParams)
                               + std::string("). Unable to compare.");
    throw eckit::BadParameter(errMsg, Here());
  }

  for (std::int32_t columnIndex = 0; columnIndex < numParams; ++columnIndex) {
    const std::string& targetColumnName = this->getName(columnIndex);
    const consts::eDataTypes targetColumnType  = this->getType(columnIndex);
    const std::string& targetColumnUnit = this->getUnit(columnIndex);

    if (srcColumnMetadata.getName(columnIndex) != targetColumnName) {
      const std::string errMsg
        = std::string("Column named ") + targetColumnName + std::string(" found at index ")
          + std::to_string(columnIndex)
          + std::string(" in targetOSDF not found at same index in srcOSDF.");
      throw eckit::BadParameter(errMsg, Here());
    }
    if (srcColumnMetadata.getUnit(columnIndex) != targetColumnUnit) {
      const std::string errMsg
        = std::string("Column named ") + targetColumnName
          + std::string(
            " does not have same units in srcColumnMetadata as in current ColumnMetadata.");
      throw eckit::BadParameter(errMsg, Here());
    }
    if (srcColumnMetadata.getType(columnIndex) != targetColumnType) {
      const std::string errMsg
        = std::string("Column named ") + targetColumnName
          + std::string(
            " does not have same type in srcColumnMetadata as in current ColumnMetadata.");
      throw eckit::BadParameter(errMsg, Here());
    }
  }
}

/// \brief Function to check whether the ReadWrite Permissions of two OSDFs match.
/// The function throws an exception if the permissions do not match and falls through otherwise.
void osdf::ColumnMetadata::validateColumnMetadataPermissions(
  const osdf::ColumnMetadata& srcColumnMetadata) const {
  // Check if comparison valid operation
  const std::int32_t numParams = this->getSizeCols();
  if (srcColumnMetadata.getSizeCols() != numParams) {
    const std::string errMsg
      = std::string("ERROR: Number of columns in the srcColumnMetadata (")
                    + std::to_string(srcColumnMetadata.getSizeCols())
                    + std::string(") does not match current ColumnMetadata (")
                    + std::to_string(numParams) + std::string("). Unable to compare.");
    throw eckit::BadParameter(errMsg, Here());
  }

  // compare permissions of columns regardless of other metadata
  for (std::int32_t columnIndex = 0; columnIndex < numParams; ++columnIndex) {
    const consts::ePermissions targetColumnPermission = this->getPermission(columnIndex);
    if (srcColumnMetadata.getPermission(columnIndex) != targetColumnPermission) {
      std::string errMsg = std::string("Column at index ") + std::to_string(columnIndex)
                           + std::string(
                             " does not have same permissions in both the current ColumnMetadata "
                             "and the srcColumnMetadata.");
      throw eckit::BadParameter(errMsg, Here());
    }
  }
}

void osdf::ColumnMetadata::validateCanWriteAllData() const {
  const std::int32_t numParams = getSizeCols();

  for (std::int32_t columnIndex = 0; columnIndex < numParams; ++columnIndex) {
    const consts::ePermissions permission = getPermission(columnIndex);
    const std::string& targetColumnName = getName(columnIndex);

    if (permission != consts::eReadWrite) {
      std::string errMsg
        = std::string("Column named ") + targetColumnName + std::string(" is set to read-only.");
      throw eckit::BadParameter(errMsg, Here());
    }
  }
}

const std::string& osdf::ColumnMetadata::getName(const std::int32_t index) const {
  if (index < 0 || index >= static_cast<std::int32_t>(columnMetadata_.size())) {
    const std::string errMsg = std::string("ERROR: Column index ") + std::to_string(index) +
          std::string(" is out of bounds.");
    throw eckit::OutOfRange(errMsg, Here());
  }
  return columnMetadata_.at(static_cast<std::size_t>(index)).getName();
}

const std::string& osdf::ColumnMetadata::getUnit(const std::int32_t index) const {
  if (index < 0 || index >= static_cast<std::int32_t>(columnMetadata_.size())) {
    const std::string errMsg = std::string("ERROR: Column index ") + std::to_string(index)
                               + std::string(" is out of bounds.");
    throw eckit::OutOfRange(errMsg, Here());
  }
  return columnMetadata_.at(static_cast<std::size_t>(index)).getUnit();
}

const osdf::consts::eDataTypes osdf::ColumnMetadata::getType(const std::int32_t index) const {
  if (index < 0 || index >= static_cast<std::int32_t>(columnMetadata_.size())) {
    const std::string errMsg = std::string("ERROR: Column index ") + std::to_string(index) +
          std::string(" is out of bounds.");
    throw eckit::OutOfRange(errMsg, Here());
  }
  return columnMetadata_.at(static_cast<std::size_t>(index)).getType();
}

const osdf::consts::ePermissions osdf::ColumnMetadata::getPermission(
  const std::int32_t index) const {
  if (index < 0 || index >= static_cast<std::int32_t>(columnMetadata_.size())) {
    const std::string errMsg = std::string("ERROR: Column index ") + std::to_string(index) +
          std::string(" is out of bounds.");
    throw eckit::OutOfRange(errMsg, Here());
  }
  return columnMetadata_.at(static_cast<std::size_t>(index)).getPermission();
}

const std::int32_t osdf::ColumnMetadata::getIndex(const std::string& name) const {
  try {
    return columnLookup_.at(name);
  } catch (std::out_of_range&) {
    const std::string errMsg = std::string("ERROR: Column of name ")
      + name + std::string(" not found. Unable to get index.");
    throw eckit::OutOfRange(errMsg, Here());
  }
}

const std::int32_t osdf::ColumnMetadata::getSizeCols() const {
  return static_cast<std::int32_t>(columnMetadata_.size());
}

const std::int64_t osdf::ColumnMetadata::getMaxId() const { return maxId_; }

std::vector<std::int32_t> osdf::ColumnMetadata::getPrintWidths(
  const std::vector<std::size_t>& valueWidths) const {
  if (valueWidths.size() != columnMetadata_.size()) {
    const std::string errMsg = std::string("ERROR: Number of value widths (")
                               + std::to_string(valueWidths.size())
                               + std::string(") does not match the number of columns (")
                               + std::to_string(columnMetadata_.size()) + std::string(").");
    throw eckit::BadParameter(errMsg, Here());
  }

  const std::size_t maxWidth = std::numeric_limits<std::int32_t>::max();
  std::vector<std::int32_t> printWidths;
  printWidths.reserve(columnMetadata_.size());
  for (std::size_t index = 0; index < columnMetadata_.size(); ++index) {
    const std::size_t width = std::max(columnMetadata_[index].getName().size(), valueWidths[index]);
    printWidths.push_back(static_cast<std::int32_t>(std::min(width, maxWidth)));
  }
  return printWidths;
}

void osdf::ColumnMetadata::print(const Functions& funcs,
                                 const std::vector<std::int32_t>& printWidths,
                                 const std::int32_t rowStringSize) const {
  oops::Log::info() << funcs.padString(consts::kSpace, rowStringSize) << consts::kBigSpace;
  for (std::size_t index = 0; index < columnMetadata_.size(); ++index) {
    oops::Log::info() << funcs.padString(columnMetadata_[index].getName(), printWidths.at(index))
                      << consts::kBigSpace;
  }
  oops::Log::info() << std::endl;
}

void osdf::ColumnMetadata::clear() {
  columnLookup_.clear();
  columnMetadata_.clear();
}

std::size_t osdf::ColumnMetadata::serialize(eckit::Buffer & bufr,
                                            const ColumnMetadata & columnMetadata) {
  // Serialize in the following format using the eckit::Buffer and
  // eckit::ResizableMemoryStream utilities.
  //
  // 1. maxId_ (int64_t)
  //      integer
  //
  // 2. columnMetadata_ (vector<ColumnMetadatum>)
  //      size_t - size of vector
  //      vector entries, each containing:
  //        string  - name
  //        string  - unit
  //        int8_t  - type
  //        int8_t  - permission
  //
  eckit::ResizableMemoryStream memStream(bufr);

  // maxId_
  memStream << columnMetadata.maxId_;

  // columnMetadata_
  memStream << columnMetadata.columnMetadata_.size();
  for (const ColumnMetadatum & col : columnMetadata.columnMetadata_) {
    memStream << col.getName();
    memStream << col.getUnit();
    memStream << col.getType();
    memStream << col.getPermission();
  }

  return memStream.position();
}

std::vector<osdf::ColumnMetadatum> osdf::ColumnMetadata::deserialize(eckit::Buffer & bufr) {
  // Follow the layout described in the serialize function.
  eckit::ResizableMemoryStream memStream(bufr);

  // maxId_
  std::int64_t maxId;
  memStream >> maxId;

  // columnMetadata_
  std::size_t numCols;
  memStream >> numCols;
  std::vector<ColumnMetadatum> columnMetadata;
  columnMetadata.reserve(numCols);
  for (std::size_t i = 0; i < numCols; ++i) {
    std::string name;
    std::string unit;
    int type_c;
    int permission_c;
    memStream >> name;
    memStream >> unit;
    memStream >> type_c;
    memStream >> permission_c;
    const consts::eDataTypes type = static_cast<consts::eDataTypes>(type_c);
    const consts::ePermissions permission = static_cast<consts::ePermissions>(permission_c);
    ColumnMetadatum col(name, unit, type, permission);
    columnMetadata.push_back(col);
  }

  return columnMetadata;
}

//----------------------------------------------------------------------
std::size_t osdf::ColumnMetadata::bufrSize(const ColumnMetadata & columnMetadata) {
  // maxId_
  std::size_t numBytes = sizeof(std::int64_t);

  // columnMetadata_
  numBytes += sizeof(std::size_t);  // size of vector
  for (const ColumnMetadatum & col : columnMetadata.columnMetadata_) {
    numBytes += col.getName().size();
    numBytes += col.getUnit().size();
    numBytes += sizeof(consts::eDataTypes);   // type_
    numBytes += sizeof(consts::ePermissions);   // permission_
  }

  return numBytes;
}
