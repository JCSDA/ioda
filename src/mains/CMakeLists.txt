# (C) Copyright 2017-2021 UCAR.
#
# This software is licensed under the terms of the Apache Licence Version 2.0
# which can be obtained at http://www.apache.org/licenses/LICENSE-2.0.

ecbuild_add_executable( TARGET  time_IodaIO.x
                        SOURCES timeIodaIO.cc
                        LIBS    ioda )


ecbuild_add_executable( TARGET  random_ObsVectorIO.x
                        SOURCES randomObsVectorIO.cc
                        LIBS    ioda )

# DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
if( HAVE_DEPRECATED_READER_POOLS )
  ecbuild_add_executable( TARGET  ioda-buildInputFileSet.x
                          SOURCES buildInputFileSet.cc
                          LIBS    ioda )
endif()

add_subdirectory( validator )
add_subdirectory( odfDemo )
add_subdirectory( filterObs )
