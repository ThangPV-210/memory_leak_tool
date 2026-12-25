# Fails to configure when mlt changes the settings of the project that includes it.
cmake_minimum_required(VERSION 3.25)
project(mlt_parent LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/parent_bin)

set(watched_variables BUILD_SHARED_LIBS BUILD_TESTING CMAKE_CXX_FLAGS CMAKE_CXX_FLAGS_DEBUG
  CMAKE_CXX_FLAGS_RELEASE CMAKE_CXX_STANDARD CMAKE_CXX_STANDARD_REQUIRED CMAKE_EXE_LINKER_FLAGS
  CMAKE_MSVC_DEBUG_INFORMATION_FORMAT CMAKE_MSVC_RUNTIME_LIBRARY CMAKE_RUNTIME_OUTPUT_DIRECTORY)
set(watched_properties COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES LINK_LIBRARIES
  LINK_OPTIONS)

function(read_settings result)
  set(settings "")
  foreach(variable IN LISTS watched_variables)
    string(APPEND settings "${variable}=${${variable}}\n")
  endforeach()
  foreach(property IN LISTS watched_properties)
    get_directory_property(value ${property})
    string(APPEND settings "${property}=${value}\n")
  endforeach()
  set(${result} "${settings}" PARENT_SCOPE)
endfunction()

read_settings(settings_before)
include(FetchContent)
FetchContent_Declare(mlt SOURCE_DIR "")
FetchContent_MakeAvailable(mlt)
read_settings(settings_after)

if(NOT settings_after STREQUAL settings_before)
  message(FATAL_ERROR "mlt changed the parent:\n${settings_before}--- became ---\n${settings_after}")
endif()

foreach(target mlt mlt_lifetime)
  foreach(property INTERFACE_COMPILE_OPTIONS INTERFACE_COMPILE_FEATURES INTERFACE_LINK_OPTIONS)
    get_target_property(value ${target} ${property})
    if(value)
      message(FATAL_ERROR "${target} forces ${property} on its users: ${value}")
    endif()
  endforeach()
endforeach()

get_target_property(mlt_options mlt_compile_options INTERFACE_COMPILE_OPTIONS)
if("/W4" IN_LIST mlt_options)
  message(FATAL_ERROR "mlt sets its own warning level inside a parent project")
endif()

if(NOT TARGET mlt::mlt_watch)
  message(FATAL_ERROR "the parent does not get mlt_watch")
endif()

get_target_property(dll_dir mlt RUNTIME_OUTPUT_DIRECTORY)
if(NOT dll_dir STREQUAL CMAKE_RUNTIME_OUTPUT_DIRECTORY)
  message(FATAL_ERROR "mlt.dll ignores the parent's output directory: ${dll_dir}")
endif()

foreach(target gtest mlt_unit_tests mlt_manual bench_alloc)
  if(TARGET ${target})
    message(FATAL_ERROR "mlt adds ${target} to the parent")
  endif()
endforeach()
