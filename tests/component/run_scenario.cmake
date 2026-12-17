# Passes only when the scenario exits with 0 and its last line is SCENARIO OK.
execute_process(COMMAND "${scenario}" RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE output ERROR_VARIABLE output)
message("${output}")
if(NOT exit_code STREQUAL "0")
  message(FATAL_ERROR "scenario exited with '${exit_code}'")
endif()
if(NOT output MATCHES "SCENARIO OK\n$")
  message(FATAL_ERROR "scenario did not end with SCENARIO OK")
endif()
