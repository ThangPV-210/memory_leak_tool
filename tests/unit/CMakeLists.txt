add_executable(mlt_unit_tests
  aggregator_test.cpp
  formatter_test.cpp
  iat_patch_test.cpp
  option_parser_test.cpp
  ptr_table_test.cpp
  report_snapshot_test.cpp
  shutdown_lock_test.cpp
  stack_depot_test.cpp
  stats_test.cpp
  version_test.cpp)
target_compile_definitions(mlt_unit_tests PRIVATE MLT_EXPECTED_VERSION="${PROJECT_VERSION}")
target_link_libraries(mlt_unit_tests PRIVATE mlt_core mlt_iat_patch mlt_report_snapshot
  mlt_compile_options GTest::gtest_main)
gtest_discover_tests(mlt_unit_tests)
