#pragma once
/*
 * (C) Copyright 2022-2026 UCAR
 *
 * This software is licensed under the terms of the Apache Licence Version 2.0
 * which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.
 */
/// \file ReaderPoolUtilsDetail.h
/// \brief Internal reader pool utilities shared by ReaderPoolUtils.cpp and
/// DeprecatedReaderPoolUtils.cpp
///
/// \details This header is internal to the ioda library and is not installed.

#include <cstddef>
#include <functional>
#include <numeric>
#include <string>
#include <vector>

#include "ioda/Variables/Variable.h"
#include "ioda/defs.h"

#include "oops/util/missingValues.h"

namespace ioda {
namespace IoPool {

/// @brief Transfer data from the source buffer to the destination variable
/// @param varName variable name
/// @param srcBuffer source memory buffer holding the source variable data
/// @param index vector of location indices used for data selection
/// @param destNlocs number of locations in destination group
/// @param doLocSelection when true apply location index selection
/// @param destBuffer destination memory buffer, holds values after index selection
/// @param destVar destitination variable
void readerSaveDestVarLocal(
        const std::string & varName, const std::vector<char> & srcBuffer,
        const std::vector<std::size_t> & index, const ioda::Dimensions_t destNlocs,
        const bool doLocSelection, std::vector<char> & destBuffer, ioda::Variable & destVar);

/// @brief determine if location selection is required for the given variable
/// @param varName variable name
/// @param firstDimName name of first dimension of variable
bool setDoLocSelection(const std::string & varName, const std::string & firstDimName);

/// @brief calculate the maximum data type size from the set of all supported data types
ioda::Dimensions_t getMaxDataTypeSize();

/// @brief calculate the number of elements in a variable after location selection
/// @details When doLocSelection is true, newNlocs replaces the first (Location) dimension
/// size in varShape. Otherwise the result is the product of all dimension sizes in varShape.
/// @param varShape variable shape (number of elements along each dimension)
/// @param newNlocs number of locations after location selection
/// @param doLocSelection when true apply location index selection
ioda::Dimensions_t calcAdjustedNumElements(const std::vector<ioda::Dimensions_t> & varShape,
                                           const ioda::Dimensions_t & newNlocs,
                                           const bool doLocSelection);

/// @brief copy srcBuffer into destBuffer, with or without location selection
/// @details With location selection, copy the locations listed in index (using
/// selectVarValues). Without it, copy numBytes bytes unchanged.
/// @param srcBuffer source memory buffer holding the source variable data
/// @param index vector of location indices used for data selection
/// @param varDataTypeSize size (in bytes) of variable data type
/// @param varShape variable shape (number of elements along each dimension)
/// @param numBytes number of bytes to copy when not doing location selection
/// @param doLocSelection when true apply location index selection
/// @param destBuffer destination memory buffer
void readerTransferBuffers(const std::vector<char> & srcBuffer,
                           const std::vector<std::size_t> & index,
                           const ioda::Dimensions_t varDataTypeSize,
                           const std::vector<ioda::Dimensions_t> & varShape,
                           const ioda::Dimensions_t numBytes,
                           const bool doLocSelection,
                           std::vector<char> & destBuffer);

//--------------------------------------------------------------------------------
template<typename DataType>
DataType getMissingValue() {
    DataType missVal = util::missingValue<DataType>();
    return missVal;
}

//--------------------------------------------------------------------------------
template <class DataType>
void selectVarValues(const std::vector<DataType> & srcBuffer,
                     const std::vector<std::size_t> & locIndices,
                     const ioda::Dimensions_t dataTypeSize,
                     const std::vector<ioda::Dimensions_t> & varShape,
                     std::vector<DataType> & destBuffer) {
    // srcBuffer and destBuffer have been resized to their proper length. locIndices
    // contains the indices referencing srcBuffer to copy into destBuffer. Both buffers
    // are the same type.
    //
    // In the case where a byte-wise buffer is used (type char) for different
    // variable types (float, int, etc) the dataTypeSize argument is used to resolve
    // offsets into the buffers. Always set dataTypeSet to 1 when the buffers are
    // matching the actual data type being used for the buffers. If using byte-wise
    // buffers, then set dataType to the size (in bytes) of the actual variable data type.
    //
    // Examples
    //    Calling this function with float buffers for the MetaData/latitude variable ->
    //          set dataTypeSize to 1
    //    Calling this function with byte-wise buffers for the
    //    ObsValue/brightnessTemperature variable that is a float date type ->
    //          set the dataTypeSize to 4
    //
    // This flexibility is being done to accommodate the special dateTime (int64_t),
    // longitude (float) and latitude (float) buffers being used in other parts of
    // the reader. Note that all other variables should transfer using the byte-wise
    // buffer which is optimal for copying data between two groups.
    //
    // Note that the number of elements per Location is equal to the product of the
    // variable dimension sizes (varShape) with the first dimension (Location) size
    // set to 1.
    const ioda::Dimensions_t count = dataTypeSize * std::accumulate(
        varShape.begin()+1, varShape.end(), 1, std::multiplies<ioda::Dimensions_t>());
    for (std::size_t i = 0; i < locIndices.size(); ++i) {
        const ioda::Dimensions_t srcStart = locIndices[i] * count;
        const ioda::Dimensions_t destStart = i * count;
        for (std::size_t j = 0; j < static_cast<size_t>(count); ++j) {
            destBuffer[destStart + j] = srcBuffer[srcStart + j];
        }
    }
}

}  // namespace IoPool
}  // namespace ioda
