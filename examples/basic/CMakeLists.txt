cmake_minimum_required(VERSION 3.25)
project(mlt_basic LANGUAGES CXX)

option(BASIC_FETCH_MLT "Build mlt from source with FetchContent instead of find_package" OFF)

if(BASIC_FETCH_MLT)
  include(FetchContent)
  FetchContent_Declare(mlt
    GIT_REPOSITORY https://github.com/ThangPV-210/memory_leak_tool.git
    GIT_TAG develop)
  FetchContent_MakeAvailable(mlt)
else()
  find_package(mlt REQUIRED)
endif()

add_executable(basic main.cpp)
target_link_libraries(basic PRIVATE mlt::mlt)

# Release has no PDB by default, and the report needs one for file(line).
target_compile_options(basic PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(basic PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>
  $<$<CONFIG:Release>:/OPT:ICF>)
