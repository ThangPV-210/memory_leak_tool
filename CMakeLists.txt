cmake_minimum_required(VERSION 3.21)
project(mlt VERSION 0.1.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "mlt supports MSVC only")
endif()

option(MLT_BUILD_TESTS "Build mlt tests" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Keep mlt.dll next to the test executables.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_subdirectory(src/core)
add_subdirectory(src/runtime)

if(MLT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
