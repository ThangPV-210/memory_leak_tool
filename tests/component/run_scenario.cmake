# Runs the scenario with the optional scenario_argument.
# Passes only when the scenario exits with 0 and its last line is SCENARIO OK.
# With exit_message set, SCENARIO OK must be followed by an mlt exit report starting with it.
execute_process(COMMAND "${scenario}" ${scenario_argument} RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE output ERROR_VARIABLE output)
message("${output}")
if(NOT exit_code STREQUAL "0")
  message(FATAL_ERROR "scenario exited with '${exit_code}'")
endif()
set(expected_ending "SCENARIO OK\n$")
set(expected_text "SCENARIO OK")
if(DEFINED exit_message)
  set(expected_ending "SCENARIO OK\n[[]mlt[]] ${exit_message}[^\n]*\n(.*\n)?Summary: [^\n]*\n$")
  set(expected_text "SCENARIO OK and an exit report starting with '${exit_message}'")
endif()
if(NOT output MATCHES "${expected_ending}")
  message(FATAL_ERROR "scenario did not end with ${expected_text}")
endif()
