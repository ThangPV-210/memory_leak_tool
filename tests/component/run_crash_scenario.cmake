# Prints the output of a scenario that must crash by writing to a null pointer; the test's pass regex
# checks the text.
execute_process(COMMAND "${scenario}" RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE output ERROR_VARIABLE output)
message("${output}")
if(NOT exit_code STREQUAL "Access violation")
  message(FATAL_ERROR "scenario did not crash as expected, exit code '${exit_code}'")
endif()
