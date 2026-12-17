/*
 * (C) Crown copyright 2024, Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#ifndef CONTAINERS_COLUMNMETADATA_H_
#define CONTAINERS_COLUMNMETADATA_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "eckit/io/Buffer.h"
#include "ioda/containers/ColumnMetadatum.h"
#include "ioda/containers/Constants.h"
#include "ioda/containers/Functions.h"

namespace osdf {
class ColumnMetadata {
 public:
  ColumnMetadata();

  const bool exists(const std::string&) const;
  const std::int32_t add(const ColumnMetadatum);
  const std::int32_t add(const std::vector<ColumnMetadatum>);

  const std::vector<ColumnMetadatum>& get() const;
  const ColumnMetadatum& get(const std::int32_t) const;
  std::vector<std::string> columnNames() const;

  void resetMaxId();
  void updateMaxId(const std::int64_t);
  void updateColumnUnit(const std::int32_t, const std::string&);
  void remove(const std::int32_t);

  void validateColumnMetadata(const ColumnMetadata& srcColumnMetadata) const;
  void validateColumnMetadataPermissions(const ColumnMetadata& srcColumnMetadata) const;
  void validateCanWriteAllData() const;
  const std::string& getName(const std::int32_t) const;
  const std::string& getUnit(const std::int32_t) const;
  const consts::eDataTypes getType(const std::int32_t) const;
  const consts::ePermissions getPermission(const std::int32_t) const;
  const std::int32_t getIndex(const std::string&) const;
  const std::int32_t getSizeCols() const;
  const std::int64_t getMaxId() const;

  /// \brief Get the printing width of each column
  /// The length of the longest value or the column-name, whichever is greater.
  /// Throws if the number of value widths differs from the number of columns.
  /// These values are not stored as they are only used in printing.
  /// \param The length of the longest printed value in each column.
  std::vector<std::int32_t> getPrintWidths(const std::vector<std::size_t>&) const;

  void print(const Functions&, const std::vector<std::int32_t>&, const std::int32_t) const;
  void clear();

  static std::size_t bufrSize(const ColumnMetadata &);
  static std::size_t serialize(eckit::Buffer &, const ColumnMetadata &);
  static std::vector<ColumnMetadatum> deserialize(eckit::Buffer &);

 private:
  std::int64_t maxId_;
  std::vector<ColumnMetadatum> columnMetadata_;
  std::unordered_map<std::string, int32_t> columnLookup_;
};
}  // namespace osdf

#endif  // CONTAINERS_COLUMNMETADATA_H_
