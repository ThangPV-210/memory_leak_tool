cmake_minimum_required(VERSION 3.25)
project(mlt VERSION 1.0.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "mlt supports MSVC only")
endif()

option(MLT_BUILD_TESTS "Build mlt tests" OFF)
option(MLT_BUILD_BENCH "Build mlt benchmarks" OFF)
option(MLT_INSTALL "Generate mlt install rules" ${PROJECT_IS_TOP_LEVEL})

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Keeps mlt.dll next to the test executables; a parent project picks its own directory.
if(PROJECT_IS_TOP_LEVEL)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
endif()

add_library(mlt_compile_options INTERFACE)
target_compile_options(mlt_compile_options INTERFACE /W4 /permissive-)

add_subdirectory(src/core)
add_subdirectory(src/runtime)
add_subdirectory(src/new)

if(MLT_INSTALL)
  include(cmake/mlt_install.cmake)
endif()

if(MLT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
  add_subdirectory(tests/component)
  add_subdirectory(tests/manual)
  add_subdirectory(tests/package)
endif()

if(MLT_BUILD_BENCH)
  add_subdirectory(bench)
endif()
