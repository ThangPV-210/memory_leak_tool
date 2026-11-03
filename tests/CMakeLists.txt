include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(mlt_unit_tests unit/version_test.cpp)
target_link_libraries(mlt_unit_tests PRIVATE mlt_core mlt::mlt GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(mlt_unit_tests)
