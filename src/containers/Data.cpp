/*
 * (C) Crown copyright 2024, Met Office
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */

#include "ioda/containers/Data.h"

#include <algorithm>
#include <cstdint>

#include "ioda/containers/Constants.h"

template<> osdf::Data<int>::Data(const std::vector<int>& values) :
           DataBase(consts::eInt), values_(values) {}
template<> osdf::Data<std::int64_t>::Data(const std::vector<std::int64_t>& values) :
           DataBase(consts::eInt64), values_(values) {}
template<> osdf::Data<float>::Data(const std::vector<float>& values) :
           DataBase(consts::eFloat), values_(values) {}
template<> osdf::Data<char>::Data(const std::vector<char>& values) :
           DataBase(consts::eChar), values_(values) {}
template<> osdf::Data<std::string>::Data(const std::vector<std::string>& values) :
           DataBase(consts::eString), values_(values) {}

template<class T>
const std::string osdf::Data<T>::getValueStr(const std::int64_t rowIndex) const {
  return std::to_string(values_.at(static_cast<std::size_t>(rowIndex)));
}

template const std::string osdf::Data<int>::getValueStr(const std::int64_t) const;
template const std::string osdf::Data<std::int64_t>::getValueStr(const std::int64_t) const;
template const std::string osdf::Data<float>::getValueStr(const std::int64_t) const;

template<>
const std::string osdf::Data<std::string>::getValueStr(const std::int64_t rowIndex) const {
  return values_.at(static_cast<std::size_t>(rowIndex));
}

template<>
const std::string osdf::Data<char>::getValueStr(const std::int64_t rowIndex) const {
  return std::string(1, values_.at(static_cast<std::size_t>(rowIndex)));
}

template<class T>
std::size_t osdf::Data<T>::getMaxValueWidth() const {
  std::size_t maxWidth = 0;
  for (std::size_t index = 0; index < values_.size(); ++index) {
    maxWidth = std::max(maxWidth, getValueStr(static_cast<std::int64_t>(index)).size());
  }
  return maxWidth;
}

template std::size_t osdf::Data<int>::getMaxValueWidth() const;
template std::size_t osdf::Data<std::int64_t>::getMaxValueWidth() const;
template std::size_t osdf::Data<float>::getMaxValueWidth() const;
template std::size_t osdf::Data<char>::getMaxValueWidth() const;

// Avoids copying every string just to measure it.
template<>
std::size_t osdf::Data<std::string>::getMaxValueWidth() const {
  std::size_t maxWidth = 0;
  for (const std::string& value : values_) {
    maxWidth = std::max(maxWidth, value.size());
  }
  return maxWidth;
}
