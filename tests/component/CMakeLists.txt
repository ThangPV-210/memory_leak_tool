# Builds a scenario exe linked to mlt and passes when its output matches PASS_REGEX.
# Write [(] instead of \\( in regexes; \\( does not survive the trip into CTest.
function(add_mlt_scenario name)
  cmake_parse_arguments(PARSE_ARGV 1 scenario "" "PASS_REGEX" "SOURCES;FAIL_REGEX;ENVIRONMENT")
  set(target scenario_${name})
  add_executable(${target} ${scenario_SOURCES})
  target_link_libraries(${target} PRIVATE mlt::mlt mlt_compile_options)

  set(fail_regex "SCENARIO FAIL")
  list(APPEND fail_regex ${scenario_FAIL_REGEX})
  add_test(NAME component.${name} COMMAND ${target})
  set_tests_properties(component.${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "${scenario_PASS_REGEX}"
    FAIL_REGULAR_EXPRESSION "${fail_regex}")
  if(scenario_ENVIRONMENT)
    set_tests_properties(component.${name} PROPERTIES ENVIRONMENT "${scenario_ENVIRONMENT}")
  endif()
endfunction()

add_mlt_scenario(no_leak SOURCES no_leak.cpp
  PASS_REGEX "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====.*SCENARIO OK")
add_mlt_scenario(single_leak SOURCES single_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====\n32 bytes in 1 blocks [(]32 B each[)]\n    scenario_single_leak.exe[+]0x.*SCENARIO OK")
add_mlt_scenario(loop_leak SOURCES loop_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 5 blocks, 80 bytes ====\n80 bytes in 5 blocks [(]16 B each[)]\n    scenario_loop_leak.exe[+]0x.*SCENARIO OK")
add_mlt_scenario(realloc_leak SOURCES realloc_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====\n48 bytes in 1 blocks [(]48 B each[)]\n    scenario_realloc_leak.exe[+]0x.*SCENARIO OK")
add_mlt_scenario(calloc_leak SOURCES calloc_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 100 bytes ====\n100 bytes in 1 blocks [(]100 B each[)]\n    scenario_calloc_leak.exe[+]0x.*SCENARIO OK")
add_mlt_scenario(stack_depth_zero SOURCES loop_leak.cpp ENVIRONMENT "MLT_OPTIONS=stack_depth=0"
  PASS_REGEX "stack_depth=0,.*==== mlt: 1 leak groups, 5 blocks, 80 bytes ====\n80 bytes in 5 blocks [(]16 B each[)]\n    [(]no stack[)]\n.*SCENARIO OK")
add_mlt_scenario(option_errors SOURCES no_leak.cpp ENVIRONMENT "MLT_OPTIONS=quiet=1 :colour=1:stack_depth"
  PASS_REGEX "invalid value '1 ' for 'quiet'\n.*unknown option 'colour'\n.*missing '=' in 'stack_depth'\n.*SCENARIO OK")
add_mlt_scenario(force_link SOURCES force_link.cpp PASS_REGEX "SCENARIO OK")

# Plugin host that loads mlt.dll at runtime; the wrapper also checks the exit code.
add_library(unload_plugin SHARED unload_plugin.cpp)
target_link_libraries(unload_plugin PRIVATE mlt_compile_options)
add_executable(scenario_dynamic_unload dynamic_unload.cpp)
target_link_libraries(scenario_dynamic_unload PRIVATE mlt_compile_options)
add_dependencies(scenario_dynamic_unload mlt unload_plugin)
add_test(NAME component.dynamic_unload
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_dynamic_unload>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
