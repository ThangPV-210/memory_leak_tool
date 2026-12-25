cmake_minimum_required(VERSION 3.25)
project(mlt_basic LANGUAGES CXX)

option(BASIC_FETCH_MLT "Build mlt from source with FetchContent instead of find_package" OFF)

if(BASIC_FETCH_MLT)
  include(FetchContent)
  # Outside this repo, use GIT_REPOSITORY and GIT_TAG as shown in the main README.
  FetchContent_Declare(mlt SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../..)
  FetchContent_MakeAvailable(mlt)
else()
  find_package(mlt 0.0.2 REQUIRED)
endif()

add_executable(basic main.cpp)
target_link_libraries(basic PRIVATE mlt::mlt)

# Release has no PDB by default, and the report needs one for file(line).
target_compile_options(basic PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(basic PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>
  $<$<CONFIG:Release>:/OPT:ICF>)

# Windows looks for mlt.dll next to the exe.
add_custom_command(TARGET basic POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:basic> $<TARGET_FILE_DIR:basic>
  COMMAND_EXPAND_LISTS)
