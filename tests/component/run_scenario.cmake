# Runs the scenario with the optional scenario_argument.
# Passes only when the scenario exits with expected_exit_code, 0 by default, and its last line is SCENARIO OK.
# With any_output set, only the exit code counts.
# With exit_message set, SCENARIO OK must be followed by an mlt exit report starting with it.
execute_process(COMMAND "${scenario}" ${scenario_argument} RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE output ERROR_VARIABLE output)
message("${output}")
if(NOT DEFINED expected_exit_code)
  set(expected_exit_code 0)
endif()
if(NOT exit_code STREQUAL expected_exit_code)
  message(FATAL_ERROR "scenario exited with '${exit_code}'")
endif()
if(any_output)
  return()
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
