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
