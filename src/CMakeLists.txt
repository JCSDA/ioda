
list( APPEND ioda_src_files
IodaTrait.h
ObsDataVector.cc
ObsDataVector.h
ObsIterator.cc
ObsIterator.h
ObsSpace.cc
ObsSpace.h
ObsSpaceAssociated.h
ObsDataIoParameters.cc
ObsDataIoParameters.h
ObsSpaceParameters.h
ObsVector.cc
ObsVector.h
OsdfFrameFacade.cpp
OsdfFrameFacade.hpp

containers/ColumnMetadata.cpp
containers/ColumnMetadata.h
containers/ColumnMetadatum.cpp
containers/ColumnMetadatum.h
containers/Constants.h
containers/Data.cpp
containers/Data.h
containers/DataBase.h
containers/DataRow.cpp
containers/DataRow.h
containers/Datum.cpp
containers/Datum.h
containers/DatumBase.h
containers/FrameMetadata.cpp
containers/FrameMetadata.h
containers/FrameCols.cpp
containers/FrameCols.h
containers/FrameColsData.cpp
containers/FrameColsData.h
containers/FrameRows.cpp
containers/FrameRows.h
containers/FrameRowsData.cpp
containers/FrameRowsData.h
containers/FrameUtils.h
containers/Functions.cpp
containers/Functions.h
containers/FunctionsCols.cpp
containers/FunctionsCols.h
containers/FunctionsRows.cpp
containers/FunctionsRows.h
containers/IColsData.h
containers/IFrameData.h
containers/IFrame.h
containers/ViewCols.cpp
containers/ViewCols.h
containers/ViewColsData.cpp
containers/ViewColsData.h
containers/ViewRows.cpp
containers/ViewRows.h
containers/ViewRowsData.cpp
containers/ViewRowsData.h

core/cxx_string.cpp
core/cxx_string.hpp
core/ioda_c_utils.cpp
core/ioda_c_utils.hpp
core/ObsDimInfo.h
core/ObsDimInfo.cc
core/FileFormat.cc
core/FileFormat.h
core/IodaUtils.cc
core/IodaUtils.h
core/ObsSourceStats.h
core/OsdfSchemaCheck.cc
core/OsdfSchemaCheck.h
core/ParameterTraitsFileFormat.cc
core/ParameterTraitsFileFormat.h
core/ParameterTraitsObsDtype.cc
core/ParameterTraitsObsDtype.h

distribution/Accumulator.h
distribution/AtlasDistribution.cc
distribution/AtlasDistribution.h
distribution/IdentityDistribution.cc
distribution/IdentityDistribution.h
distribution/Distribution.cc
distribution/Distribution.h
distribution/DistributionFactory.cc
distribution/DistributionFactory.h
distribution/DistributionParametersBase.h
distribution/DistributionUtils.cc
distribution/DistributionUtils.h
distribution/InefficientDistribution.cc
distribution/InefficientDistribution.h
distribution/InefficientDistributionAccumulator.h
distribution/GeneralDistributionAccumulator.h
distribution/Halo.cc
distribution/Halo.h
distribution/PairOfDistributions.cc
distribution/PairOfDistributions.h
distribution/PairOfDistributionsAccumulator.h
distribution/ReplicaOfGeneralDistribution.cc
distribution/ReplicaOfGeneralDistribution.h
distribution/ReplicaOfNonoverlappingDistribution.cc
distribution/ReplicaOfNonoverlappingDistribution.h
distribution/NonoverlappingDistribution.cc
distribution/NonoverlappingDistribution.h
distribution/NonoverlappingDistributionAccumulator.h
distribution/RoundRobin.cc
distribution/RoundRobin.h
distribution/SelectedRanks.cc
distribution/SelectedRanks.h

ioPool/IoPoolBase.cpp
ioPool/IoPoolBase.h
ioPool/IoPoolParameters.h
ioPool/ReaderPoolBase.cpp
ioPool/ReaderPoolBase.h
ioPool/ReaderPoolFactory.cpp
ioPool/ReaderPoolFactory.h
ioPool/ReaderPoolUtils.cpp
ioPool/ReaderPoolUtils.h
ioPool/ReaderSinglePoolAllTasks.cpp
ioPool/ReaderSinglePoolAllTasks.h
ioPool/WriterPoolBase.cpp
ioPool/WriterPoolBase.h
ioPool/WriterPoolFactory.cpp
ioPool/WriterPoolFactory.h
ioPool/WriterPoolUtils.cpp
ioPool/WriterPoolUtils.h
ioPool/WriterSinglePool.cpp
ioPool/WriterSinglePool.h

obsIoPool/ObsIoPool.cpp
obsIoPool/ObsIoPool.hpp

reader/distribute/distributeObs.cpp
reader/distribute/distributeObs.hpp
reader/distribute/osdfDistributeUtils.cpp
reader/distribute/osdfDistributeUtils.hpp
reader/filter/filterObs.cpp
reader/filter/filterObs.hpp
reader/load/loadObs.cpp
reader/load/loadObs.hpp
reader/load/loadObsFromNetcdf.cpp
reader/load/loadObsFromNetcdf.hpp
reader/load/loadObsFromGenerators.cpp
reader/load/loadObsFromGenerators.hpp
reader/load/loadObsFromOdb.cpp
reader/load/loadObsFromOdb.hpp
reader/load/storeGenDataInFrame.cpp
reader/load/storeGenDataInFrame.hpp
reader/ObsReader.cpp
reader/ObsReader.hpp

writer/ObsWriter.cpp
writer/ObsWriter.hpp
writer/collect/collectObs.cpp
writer/collect/collectObs.hpp
writer/save/saveObs.cpp
writer/save/saveObs.hpp
writer/save/saveObsToNetcdf.cpp
writer/save/saveObsToNetcdf.hpp
writer/save/saveObsToOdb.cpp
writer/save/saveObsToOdb.hpp

c_obsdatavector_int.hpp
c_obsdatavector_int.cpp
)

list( APPEND ioda_src_files
obsspace_mod.F90
obsdatavector_int_mod.f90
core/obsspace_f.cc
core/obsspace_f.h
core/cxx_str_mod.f90
core/f_c_str_mod.f90
)

list( APPEND ioda_fortran_interface_includes
obsspace_interface.f
)

# DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
# The deprecated io pool readers register themselves with ReaderPoolFactory, so leaving
# them out of the build is all it takes to disable them.
if( HAVE_DEPRECATED_READER_POOLS )
  list( APPEND ioda_src_files
  ioPool/DeprecatedReaderPoolUtils.cpp
  ioPool/DeprecatedReaderPoolUtils.h
  ioPool/NonoverlappingReaderPool.cpp
  ioPool/NonoverlappingReaderPool.h
  ioPool/ReaderPrepInputFiles.cpp
  ioPool/ReaderPrepInputFiles.h
  ioPool/ReaderSinglePool.cpp
  ioPool/ReaderSinglePool.h
  )
endif()

include(GNUInstallDirs)
ecbuild_add_library( TARGET ${PROJECT_NAME}
                     SOURCES ${${PROJECT_NAME}_src_files}
                     INSTALL_HEADERS LISTED
                     HEADER_DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/${PROJECT_NAME}
                     LINKER_LANGUAGE CXX )

# Mark Boost as a system library to silence compiler warnings from Boost headers
# Ditto for Eigen and NetCDF-CXX
target_include_directories( ${PROJECT_NAME} SYSTEM PUBLIC ${Boost_INCLUDE_DIRS} )
target_include_directories( ${PROJECT_NAME} SYSTEM PUBLIC ${EIGEN3_INCLUDE_DIRS} )
target_include_directories( ${PROJECT_NAME} SYSTEM PUBLIC ${NetCDF_CXX_INCLUDE_DIRS} )

target_link_libraries( ${PROJECT_NAME} PUBLIC ioda_engines )
target_link_libraries( ${PROJECT_NAME} PUBLIC fckit )
target_link_libraries( ${PROJECT_NAME} PUBLIC ${oops_LIBRARIES} )
target_link_libraries( ${PROJECT_NAME} PRIVATE NetCDF::NetCDF_CXX )

#Configure include directory layout for build-tree to match install-tree
set(BUILD_DIR_INCLUDE_PATH ${CMAKE_BINARY_DIR}/${PROJECT_NAME}/include)
add_custom_target(${PROJECT_NAME}_headers ALL
                    COMMAND ${CMAKE_COMMAND} -E make_directory ${BUILD_DIR_INCLUDE_PATH}
                    COMMAND ${CMAKE_COMMAND} -E create_symlink ${CMAKE_CURRENT_SOURCE_DIR} ${BUILD_DIR_INCLUDE_PATH}/${PROJECT_NAME})
add_dependencies(${PROJECT_NAME} ${PROJECT_NAME}_headers)

target_include_directories(${PROJECT_NAME} PUBLIC
    $<BUILD_INTERFACE:${BUILD_DIR_INCLUDE_PATH}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/engines/ioda/include>)

#Fortran file interfaces templates
install(FILES ${ioda_fortran_interface_includes} DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/ioda)

#Fortran module output directory for build and install interfaces
set(MODULE_DIR module/${PROJECT_NAME}/${CMAKE_Fortran_COMPILER_ID}/${CMAKE_Fortran_COMPILER_VERSION})
set_target_properties(${PROJECT_NAME} PROPERTIES Fortran_MODULE_DIRECTORY ${CMAKE_BINARY_DIR}/${MODULE_DIR})
install(DIRECTORY ${CMAKE_BINARY_DIR}/${MODULE_DIR}/ DESTINATION ${MODULE_DIR})
target_include_directories(${PROJECT_NAME} INTERFACE
                              $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/${MODULE_DIR}>
                              $<INSTALL_INTERFACE:${MODULE_DIR}>)

