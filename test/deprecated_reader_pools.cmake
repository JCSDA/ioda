# DEPRECATED(reader pools): remove with the DEPRECATED_READER_POOLS build option
#
# Tests of the deprecated io pool readers (SinglePool, NonoverlappingPool, PrepInputFiles)
# and ioda-buildInputFileSet.x. See ioda issue #1984.
#
# These tests may depend on tests registered in CMakeLists.txt, never the reverse.
# This file is include()d from CMakeLists.txt before the test input symlinks and
# work directories are created.

file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/testinput/deprecated_reader_pools)

list( APPEND ioda_test_input
  testinput/deprecated_reader_pools/iodatest_build_amsua_n19_file_set.yaml
  testinput/deprecated_reader_pools/iodatest_build_amsua_n19_file_set_mpi7.yaml
  testinput/deprecated_reader_pools/iodatest_build_gnssro_file_set.yaml
  testinput/deprecated_reader_pools/iodatest_build_gnssro_file_set_mpi7.yaml
  testinput/deprecated_reader_pools/iodatest_build_sondes_file_set.yaml
  testinput/deprecated_reader_pools/iodatest_build_sondes_file_set_mpi7.yaml
  testinput/deprecated_reader_pools/iodatest_build_windborne_file_set.yaml
  testinput/deprecated_reader_pools/iodatest_build_windborne_file_set_mpi7.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_2.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_3.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_4.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_2.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_3.yaml
  testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_4.yaml
  testinput/deprecated_reader_pools/iodatest_io_pool_factory_deprecated.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_empty_obs_file_mpi_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_empty_obs_file_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_filter_to_zero_obs_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_grouping_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_mpi_2_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_mpi_4_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_mpi_2_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_mpi_4_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_def_odc_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_def_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_odc_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_mpi_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_atms_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_atms_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_empty_obs_file_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_radar_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_single_frame_multiple_channels_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_single_frame_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_odc_two_frames_parallel_io_nonoverlapping_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_obsspace_zero_obs_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_time_io_reader_pool.yaml
  testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_ext_file_prep.yaml
  testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_ext_file_prep_mpi7.yaml
  testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_odc.yaml
)

# Work directories for the new reader. Make one entry per test that is using
# the work directory. This is done so that two tests running at the same time
# (ie, running ctest -j8) do not collide.
list( APPEND ioda_test_work_directories
  testwork/obsspace_empty_obs_file_mpi_reader_pool
  testwork/obsspace_empty_obs_file_reader_pool
  testwork/obsspace_filter_to_zero_obs_reader_pool
  testwork/obsspace_grouping_reader_pool
  testwork/obsspace_index_recnum_reader_pool
  testwork/obsspace_index_recnum_mpi_2_reader_pool
  testwork/obsspace_index_recnum_mpi_4_reader_pool
  testwork/obsspace_index_recnum_twfilt_reader_pool
  testwork/obsspace_index_recnum_twfilt_mpi_2_reader_pool
  testwork/obsspace_index_recnum_twfilt_mpi_4_reader_pool
  testwork/obsspace_missing_obs_file_error_odc_reader_pool
  testwork/obsspace_missing_obs_file_error_reader_pool
  testwork/obsspace_missing_obs_file_error_def_odc_reader_pool
  testwork/obsspace_missing_obs_file_error_def_reader_pool
  testwork/obsspace_mpi_reader_pool
  testwork/obsspace_odc_atms_reader_pool
  testwork/obsspace_odc_reader_pool
  testwork/obsspace_reader_pool
  testwork/obsspace_zero_obs_reader_pool
  testwork/time_io_reader_pool
  testwork/time_io_reader_pool_odc
  testwork/build_file_set
  testwork/build_file_set_mpi7
  testwork/distribution_mpi_2
  testwork/distribution_mpi_3
  testwork/distribution_mpi_4
)

###### Repeat the masterandreplica tests using the new io pool based reader #####
ecbuild_add_test( TARGET  ioda_distribution_clean_build_file_set_files
                  COMMAND rm
                  ARGS    "-f"
                    "testwork/distribution_mpi_2/obsspace_grouping_round_robin_prep_file_info.nc4"
                    "testwork/distribution_mpi_2/obsspace_grouping_round_robin_0000.nc4"
                    "testwork/distribution_mpi_3/obsspace_grouping_round_robin_prep_file_info.nc4"
                    "testwork/distribution_mpi_3/obsspace_grouping_round_robin_0000.nc4"
                    "testwork/distribution_mpi_4/obsspace_grouping_round_robin_prep_file_info.nc4"
                    "testwork/distribution_mpi_4/obsspace_grouping_round_robin_0000.nc4" )

# build file sets for obsspace_grouping, communicator target sizes 2, 3, 4
ecbuild_add_test( TARGET  ioda_distribution_build_round_robin_mpi_2_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_2.yaml"
                  TEST_DEPENDS ioda_distribution_clean_build_file_set_files )

ecbuild_add_test( TARGET  ioda_distribution_build_round_robin_mpi_3_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_3.yaml"
                  TEST_DEPENDS ioda_distribution_clean_build_file_set_files )

ecbuild_add_test( TARGET  ioda_distribution_build_round_robin_mpi_4_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_build_round_robin_mpi_4.yaml"
                  TEST_DEPENDS ioda_distribution_clean_build_file_set_files )

# run distribution tests using the input file sets generated in the above tests
ecbuild_add_test( TARGET  ioda_distribution_masterandreplica_io_pool_mpi_2
                  MPI     2
                  COMMAND ioda_distribution
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_2.yaml"
                  LIBS  ioda_test
                  TEST_DEPENDS ioda_distribution_build_round_robin_mpi_2_file_set )

ecbuild_add_test( TARGET  ioda_distribution_masterandreplica_io_pool_mpi_3
                  MPI     3
                  COMMAND ioda_distribution
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_3.yaml"
                  LIBS  ioda_test
                  TEST_DEPENDS ioda_distribution_build_round_robin_mpi_3_file_set )

ecbuild_add_test( TARGET  ioda_distribution_masterandreplica_io_pool_mpi_4
                  MPI     4
                  COMMAND ioda_distribution
                  ARGS    "testinput/deprecated_reader_pools/iodatest_distribution_masterandreplica_io_pool_mpi_4.yaml"
                  LIBS  ioda_test
                  TEST_DEPENDS ioda_distribution_build_round_robin_mpi_4_file_set )

ecbuild_add_test( TARGET  ioda_obsspace_reader_pool
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_reader_pool.yaml"
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_reader_pool_osdf_parity_1
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_reader_pool.nc4
                          testoutput/diagout_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_reader_pool
                               ioda_obsspace_reader_pool_osdf )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_reader_pool_osdf_parity_2
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_with_groups_reader_pool.nc4
                          testoutput/diagout_with_groups_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_reader_pool
                               ioda_obsspace_reader_pool_osdf )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_reader_pool_osdf_parity_3
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_with_groups_twfilt_reader_pool.nc4
                          testoutput/diagout_with_groups_twfilt_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_reader_pool
                               ioda_obsspace_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_reader_pool
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_empty_obs_file_reader_pool.yaml"
                  LIBS  ioda_test
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_reader_pool_osdf_parity_1
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.empty_obs_file_reader_pool.nc4
                          testoutput/ospace.empty_obs_file_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_empty_obs_file_reader_pool
                               ioda_obsspace_empty_obs_file_reader_pool_osdf )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_reader_pool_osdf_parity_2
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.empty_obs_file_with_channels_reader_pool.nc4
                          testoutput/ospace.empty_obs_file_with_channels_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_empty_obs_file_reader_pool
                               ioda_obsspace_empty_obs_file_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_mpi_reader_pool
                  MPI 4
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_empty_obs_file_mpi_reader_pool.yaml"
                  LIBS  ioda_test
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_mpi_reader_pool_osdf_parity_1
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.empty_obs_file_mpi_reader_pool.nc4
                          testoutput/ospace.empty_obs_file_mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_empty_obs_file_mpi_reader_pool
                               ioda_obsspace_empty_obs_file_mpi_reader_pool_osdf )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_empty_obs_file_mpi_reader_pool_osdf_parity_2
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.empty_obs_file_with_channels_mpi_reader_pool.nc4
                          testoutput/ospace.empty_obs_file_with_channels_mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_empty_obs_file_mpi_reader_pool
                               ioda_obsspace_empty_obs_file_mpi_reader_pool_osdf )

# new reader
ecbuild_add_test( TARGET  ioda_obsspace_missing_obs_file_error_reader_pool
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          hdf5
                          "${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                          testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_reader_pool.yaml"
                          testoutput/ospace.missing_obs_file_error_reader_pool.nc4
                          0.0
                          N
                          Y
                  )

ecbuild_add_test( TARGET  ioda_obsspace_missing_obs_file_error_def_reader_pool
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          hdf5
                          "${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                          testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_def_reader_pool.yaml"
                          testoutput/ospace.missing_obs_file_error_def_reader_pool.nc4
                          0.0
                          N
                          Y
                  )

if (odc_FOUND)

  # new reader
  ecbuild_add_test( TARGET  ioda_obsspace_missing_obs_file_error_odc_reader_pool
                    TYPE    SCRIPT
                    COMMAND bash
                    ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                            hdf5
                            "${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                            testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_odc_reader_pool.yaml"
                            testoutput/ospace.missing_obs_file_error_odc_reader_pool.nc4
                            0.0
                            N
                            Y
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_missing_obs_file_error_def_odc_reader_pool
                    TYPE    SCRIPT
                    COMMAND bash
                    ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                            hdf5
                            "${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                            testinput/deprecated_reader_pools/iodatest_obsspace_missing_obs_file_error_def_odc_reader_pool.yaml"
                            testoutput/ospace.missing_obs_file_error_def_odc_reader_pool.nc4
                            0.0
                            N
                            Y
                    )

endif()

ecbuild_add_test( TARGET  ioda_obsspace_grouping_reader_pool
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_grouping_reader_pool.yaml"
                  LIBS  ioda_test
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_reader_pool
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_mpi_2_reader_pool
                  MPI 2
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_mpi_2_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_mpi_4_reader_pool
                  MPI 4
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_mpi_4_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_twfilt_reader_pool
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_twfilt_mpi_2_reader_pool
                  MPI 2
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_mpi_2_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_index_recnum_twfilt_mpi_4_reader_pool
                  MPI 4
                  COMMAND ioda_obsspace_index_recnum
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_index_recnum_twfilt_mpi_4_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool
                  MPI     2
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_mpi_reader_pool.yaml"
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

# Content equality, not bitwise: the two writers differ in row order and attributes.
ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool_osdf_parity_1
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_mpi_reader_pool.nc4
                          testoutput/diagout_mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_mpi_reader_pool
                               ioda_obsspace_mpi_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool_osdf_parity_2
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.generate.random.mpi_reader_pool.nc4
                          testoutput/ospace.generate.random.mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_mpi_reader_pool
                               ioda_obsspace_mpi_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool_osdf_parity_3
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/ospace.generate.list.mpi_reader_pool.nc4
                          testoutput/ospace.generate.list.mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_mpi_reader_pool
                               ioda_obsspace_mpi_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool_osdf_parity_4
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_with_groups_mpi_reader_pool.nc4
                          testoutput/diagout_with_groups_mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_mpi_reader_pool
                               ioda_obsspace_mpi_reader_pool_osdf )

ecbuild_add_test( TARGET  ioda_obsspace_mpi_reader_pool_osdf_parity_5
                  TYPE    SCRIPT
                  COMMAND ${Python3_EXECUTABLE}
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare_obs.py
                          testoutput/diagout_with_groups_twfilt_mpi_reader_pool.nc4
                          testoutput/diagout_with_groups_twfilt_mpi_reader_pool_osdf.nc4
                  TEST_DEPENDS ioda_obsspace_mpi_reader_pool
                               ioda_obsspace_mpi_reader_pool_osdf )

if (odc_FOUND)

  ecbuild_add_test( TARGET  ioda_obsspace_odc_reader_pool
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_reader_pool.yaml"
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_atms_reader_pool
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_atms_reader_pool.yaml"
                    )

endif()

# Note: This test is for ObsGroup only, since the "reader_pool" naming refers to
# the ObsGroup based reader pool, which is slated for deprecation. In general,
# any SinglePool based reader falls into the "only test with ObsGroup" category.
ecbuild_add_test( TARGET  ioda_obsspace_zero_obs_reader_pool
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_zero_obs_reader_pool.yaml"
                  LIBS  ioda_test
                  )

ecbuild_add_test( TARGET  ioda_obsspace_filter_to_zero_obs_reader_pool
                  COMMAND ioda_obsspace
                  ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_filter_to_zero_obs_reader_pool.yaml"
                  LIBS  ioda_test
                  ENVIRONMENT IODA_TEST_CONTAINER=ObsGroup
                  )

# this test creates new output files
ecbuild_add_test( TARGET  ioda_time_io_reader_pool
                  COMMAND ${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_time_io_reader_pool.yaml"
                  TEST_DEPENDS ioda_clean_time_io_files )

# the following tests compare the output files
ecbuild_add_test( TARGET  ioda_time_io_cmp_sondes_reader_pool
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool) sondes"
                          sondes_obs_2018041500_m_time_reader_pool.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool)

ecbuild_add_test( TARGET  ioda_time_io_cmp_amsua_n19_reader_pool
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool) AMSU-A NOAA19"
                          amsua_n19_obs_2018041500_m_time_reader_pool.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool)

ecbuild_add_test( TARGET  ioda_time_io_cmp_gnssro_reader_pool
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool) GNSSRO"
                          gnssro_obs_2021080606_s_time_reader_pool.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool)

if (odc_FOUND)

  # this test creates new output files
  ecbuild_add_test( TARGET  ioda_time_io_reader_pool_odc
                    COMMAND ${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                    ARGS    "testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_odc.yaml"
                    TEST_DEPENDS ioda_clean_time_io_files_odc )

  # the following tests compare the output files
  ecbuild_add_test( TARGET  ioda_time_io_cmp_aircraft_reader_pool_odc
                    TYPE    SCRIPT
                    COMMAND bash
                    ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                            odb
                            "echo Checking time io (reader pool) aircraft"
                            aircraft_time_reader_pool.odb
                    TEST_DEPENDS ioda_time_io_reader_pool_odc)

  ecbuild_add_test( TARGET  ioda_time_io_cmp_atms_reader_pool_odc
                    TYPE    SCRIPT
                    COMMAND bash
                    ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                            odb
                            "echo Checking time io (reader pool) ATMS"
                            atms_time_reader_pool.odb
                    TEST_DEPENDS ioda_time_io_reader_pool_odc)

endif()

#####################################################################
# Test the new reader with externally prepared input files
#####################################################################

# this test creates new output files
ecbuild_add_test( TARGET  ioda_time_io_reader_pool_ext_file_prep
                  COMMAND ${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_ext_file_prep.yaml"
                  TEST_DEPENDS ioda_clean_time_io_files
                               ioda_build_amsua_n19_file_set
                               ioda_build_gnssro_file_set
                               ioda_build_windborne_file_set
                               ioda_build_sondes_file_set )

# the following tests compare the output files
ecbuild_add_test( TARGET  ioda_time_io_cmp_sondes_reader_pool_ext_file_prep
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) sondes"
                          sondes_obs_2018041500_m_time_reader_pool_ext_file_prep.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep )

ecbuild_add_test( TARGET  ioda_time_io_cmp_amsua_n19_reader_pool_ext_file_prep
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) AMSU-A NOAA19"
                          amsua_n19_obs_2018041500_m_time_reader_pool_ext_file_prep.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep )

ecbuild_add_test( TARGET  ioda_time_io_cmp_gnssro_reader_pool_ext_file_prep
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) GNSSRO"
                          gnssro_obs_2021080606_s_time_reader_pool_ext_file_prep.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep)

ecbuild_add_test( TARGET  ioda_time_io_cmp_windborne_reader_pool_ext_file_prep
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) Windborne"
                          windborne_obs_2022021600_s_time_reader_pool_ext_file_prep.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep)

# this test creates new output files
ecbuild_add_test( TARGET  ioda_time_io_reader_pool_ext_file_prep_mpi7
                  MPI 7
                  COMMAND ${CMAKE_BINARY_DIR}/bin/time_IodaIO.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_time_io_reader_pool_ext_file_prep_mpi7.yaml"
                  TEST_DEPENDS ioda_clean_time_io_files
                               ioda_build_amsua_n19_file_set_mpi7
                               ioda_build_gnssro_file_set_mpi7
                               ioda_build_windborne_file_set_mpi7
                               ioda_build_sondes_file_set_mpi7 )

# the following tests compare the output files
ecbuild_add_test( TARGET  ioda_time_io_cmp_sondes_reader_pool_ext_file_prep_mpi7
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) sondes"
                          sondes_obs_2018041500_m_time_reader_pool_ext_file_prep_mpi7.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep_mpi7)

ecbuild_add_test( TARGET  ioda_time_io_cmp_amsua_n19_reader_pool_ext_file_prep_mpi7
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) AMSU-A NOAA19"
                          amsua_n19_obs_2018041500_m_time_reader_pool_ext_file_prep_mpi7.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep_mpi7)

ecbuild_add_test( TARGET  ioda_time_io_cmp_gnssro_reader_pool_ext_file_prep_mpi7
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) GNSSRO"
                          gnssro_obs_2021080606_s_time_reader_pool_ext_file_prep_mpi7.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep_mpi7)

ecbuild_add_test( TARGET  ioda_time_io_cmp_windborne_reader_pool_ext_file_prep_mpi7
                  TYPE    SCRIPT
                  COMMAND bash
                  ARGS    ${CMAKE_BINARY_DIR}/bin/ioda_compare.sh
                          netcdf
                          "echo Checking time io (reader pool ext file prep) Windborne"
                          windborne_obs_2022021600_s_time_reader_pool_ext_file_prep_mpi7.nc4
                  TEST_DEPENDS ioda_time_io_reader_pool_ext_file_prep_mpi7)

#####################################################################
# Test the ioda-buildInputFileSet.x app
#####################################################################

# this test removes the output files from prior testing
ecbuild_add_test( TARGET  ioda_clean_build_file_set_files
                  COMMAND rm
                  ARGS    "-f"
                    "testwork/build_file_set/amsua_n19_obs_2018041500_m_prep_file_info.nc4"
                    "testwork/build_file_set/amsua_n19_obs_2018041500_m_0000.nc4"
                    "testwork/build_file_set/sondes_obs_2018041500_m_prep_file_info.nc4"
                    "testwork/build_file_set/sondes_obs_2018041500_m_0000.nc4"
                    "testwork/build_file_set/gnssro_obs_2021080606_s_prep_file_info.nc4"
                    "testwork/build_file_set/gnssro_obs_2021080606_s_0000.nc4"
                    "testwork/build_file_set/windborne_obs_20220216T00_s_prep_file_info.nc4"
                    "testwork/build_file_set/windborne_obs_20220216T00_s_0000.nc4"
                    "testwork/build_file_set_mpi7/amsua_n19_obs_2018041500_m_prep_file_info_mpi7.nc4"
                    "testwork/build_file_set_mpi7/amsua_n19_obs_2018041500_m_mpi7_0000.nc4"
                    "testwork/build_file_set_mpi7/amsua_n19_obs_2018041500_m_mpi7_0001.nc4"
                    "testwork/build_file_set_mpi7/amsua_n19_obs_2018041500_m_mpi7_0002.nc4"
                    "testwork/build_file_set_mpi7/amsua_n19_obs_2018041500_m_mpi7_0003.nc4"
                    "testwork/build_file_set_mpi7/sondes_obs_2018041500_m_prep_file_info_mpi7.nc4"
                    "testwork/build_file_set_mpi7/sondes_obs_2018041500_m_mpi7_0000.nc4"
                    "testwork/build_file_set_mpi7/sondes_obs_2018041500_m_mpi7_0001.nc4"
                    "testwork/build_file_set_mpi7/sondes_obs_2018041500_m_mpi7_0002.nc4"
                    "testwork/build_file_set_mpi7/sondes_obs_2018041500_m_mpi7_0003.nc4"
                    "testwork/build_file_set_mpi7/gnssro_obs_2021080606_s_prep_file_info_mpi7.nc4"
                    "testwork/build_file_set_mpi7/gnssro_obs_2021080606_s_mpi7_0000.nc4"
                    "testwork/build_file_set_mpi7/gnssro_obs_2021080606_s_mpi7_0001.nc4"
                    "testwork/build_file_set_mpi7/gnssro_obs_2021080606_s_mpi7_0002.nc4"
                    "testwork/build_file_set_mpi7/gnssro_obs_2021080606_s_mpi7_0003.nc4"
                    "testwork/build_file_set_mpi7/windborne_obs_2021080606_s_mpi7_0000.nc4"
                    "testwork/build_file_set_mpi7/windborne_obs_2021080606_s_mpi7_0001.nc4"
                    "testwork/build_file_set_mpi7/windborne_obs_2021080606_s_mpi7_0002.nc4"
                    "testwork/build_file_set_mpi7/windborne_obs_2021080606_s_mpi7_0003.nc4" )

# amsua n19, communicator target size 1
ecbuild_add_test( TARGET  ioda_build_amsua_n19_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_amsua_n19_file_set.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# sondes, communicator target size 1
ecbuild_add_test( TARGET  ioda_build_sondes_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_sondes_file_set.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# gnssro, communicator target size 1
ecbuild_add_test( TARGET  ioda_build_gnssro_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_gnssro_file_set.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# windborne, communicator target size 1
ecbuild_add_test( TARGET  ioda_build_windborne_file_set
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_windborne_file_set.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# amsua n19, communicator target size 7
ecbuild_add_test( TARGET  ioda_build_amsua_n19_file_set_mpi7
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_amsua_n19_file_set_mpi7.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# sondes, communicator target size 7
ecbuild_add_test( TARGET  ioda_build_sondes_file_set_mpi7
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_sondes_file_set_mpi7.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# gnssro, communicator target size 7
ecbuild_add_test( TARGET  ioda_build_gnssro_file_set_mpi7
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_gnssro_file_set_mpi7.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

# windborne, communicator target size 7
ecbuild_add_test( TARGET  ioda_build_windborne_file_set_mpi7
                  COMMAND ${CMAKE_BINARY_DIR}/bin/ioda-buildInputFileSet.x
                  ARGS    "testinput/deprecated_reader_pools/iodatest_build_windborne_file_set_mpi7.yaml"
                  TEST_DEPENDS ioda_clean_build_file_set_files )

#####################################################################
# NonoverlappingPool halves of the ODB parallel io tests (the OSDF halves are in CMakeLists.txt)
#####################################################################

if (odc_FOUND)

  ecbuild_add_test( TARGET  ioda_obsspace_odc_atms_parallel_io_nonoverlapping_pool
                    MPI     2
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_atms_parallel_io_nonoverlapping_pool.yaml"
                    )

  # Dependency added as both tests write to the same output 
  # Tests write output to check for non-overlapping io-pool failure mode which caused a hang 
  # (The output is not compared so we can reuse the file-name if we avoid a race condition)
  ecbuild_add_test( TARGET  ioda_obsspace_odc_atms_parallel_io_single_process_nonoverlapping_pool
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_atms_parallel_io_nonoverlapping_pool.yaml"
                    TEST_DEPENDS ioda_obsspace_odc_atms_parallel_io_nonoverlapping_pool 
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_empty_obs_file_parallel_io_nonoverlapping_pool
                    MPI     2
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_empty_obs_file_parallel_io_nonoverlapping_pool.yaml"
                    LIBS    ioda_test
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_radar_parallel_io_nonoverlapping_pool
                    MPI     2
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_radar_parallel_io_nonoverlapping_pool.yaml"
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_single_frame_parallel_io_nonoverlapping_pool
                    MPI     2
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_single_frame_parallel_io_nonoverlapping_pool.yaml"
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_single_frame_multiple_channels_parallel_io_nonoverlapping_pool
                    MPI     2
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_single_frame_multiple_channels_parallel_io_nonoverlapping_pool.yaml"
                    )

  ecbuild_add_test( TARGET  ioda_obsspace_odc_two_frames_parallel_io_nonoverlapping_pool
                    MPI     4
                    COMMAND ioda_obsspace
                    ARGS    "testinput/deprecated_reader_pools/iodatest_obsspace_odc_two_frames_parallel_io_nonoverlapping_pool.yaml"
                    )

endif()

#####################################################################
# SinglePool case of the io pool factory test
#####################################################################

ecbuild_add_test( TARGET  ioda_io_pool_factory_deprecated
                  COMMAND ioda_io_pool_factory
                  ARGS    "testinput/deprecated_reader_pools/iodatest_io_pool_factory_deprecated.yaml"
                  )
