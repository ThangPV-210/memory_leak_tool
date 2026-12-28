# Configures a parent project that pulls mlt in with FetchContent; nothing is built or downloaded.
add_test(NAME package.subproject
  COMMAND ${CMAKE_COMMAND} --fresh -S ${CMAKE_CURRENT_SOURCE_DIR}/subproject
          -B ${CMAKE_CURRENT_BINARY_DIR}/subproject_$<CONFIG>
          -G ${CMAKE_GENERATOR} -A x64 -DFETCHCONTENT_SOURCE_DIR_MLT=${PROJECT_SOURCE_DIR})

add_test(NAME package.x64_only
  COMMAND ${CMAKE_COMMAND} -Dexpected_exit_code=1
          -P ${PROJECT_SOURCE_DIR}/tests/component/check_exit_code.cmake
          -- ${CMAKE_COMMAND} --fresh -S ${PROJECT_SOURCE_DIR}
          -B ${CMAKE_CURRENT_BINARY_DIR}/win32_$<CONFIG> -G ${CMAKE_GENERATOR} -A Win32)
set_tests_properties(package.x64_only PROPERTIES
  PASS_REGULAR_EXPRESSION "mlt supports x64 only, not 'X86'"
  FAIL_REGULAR_EXPRESSION "the program exited with")

add_test(NAME package.warning_filter
  COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_SOURCE_DIR}/warning_filter.cmake)

# Builds and runs examples/basic with mlt pulled in through FetchContent.
add_test(NAME package.fetch_content
  COMMAND ${CMAKE_COMMAND} -Dsource_dir=${PROJECT_SOURCE_DIR}
          -Dwork_dir=${CMAKE_CURRENT_BINARY_DIR}/fetch_warning_$<CONFIG> -Dconfig=$<CONFIG>
          -Dgenerator=${CMAKE_GENERATOR} -P ${CMAKE_CURRENT_SOURCE_DIR}/fetch_content.cmake)

# Builds and installs the package, then builds and runs examples/basic against it.
# Both work directories have "warning" in their name, which must not count as one.
# It covers every config by itself, so one ctest config runs it.
add_test(NAME package.find_package CONFIGURATIONS Debug
  COMMAND ${CMAKE_COMMAND} -Dsource_dir=${PROJECT_SOURCE_DIR}
          -Dwork_dir=${CMAKE_CURRENT_BINARY_DIR}/find_warning
          -Dgenerator=${CMAKE_GENERATOR} -P ${CMAKE_CURRENT_SOURCE_DIR}/find_package.cmake)

# The slowest of these builds mlt twice and takes one minute.
get_property(package_tests DIRECTORY PROPERTY TESTS)
set_tests_properties(${package_tests} PROPERTIES TIMEOUT 600)
