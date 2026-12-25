cmake_minimum_required(VERSION 3.25)
project(mlt VERSION 0.0.1 LANGUAGES CXX ASM_MASM)

if(NOT MSVC)
  message(FATAL_ERROR "mlt supports MSVC only")
endif()
if(NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
  message(FATAL_ERROR "mlt supports x64 only, not '${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}'")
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
target_compile_options(mlt_compile_options INTERFACE /permissive-)
# A parent's own /W3 would make cl warn about the override (D9025).
if(PROJECT_IS_TOP_LEVEL)
  target_compile_options(mlt_compile_options INTERFACE /W4)
endif()

add_subdirectory(src/core)
add_subdirectory(src/runtime)
add_subdirectory(src/new)
add_subdirectory(tools/mlt_watch)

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
