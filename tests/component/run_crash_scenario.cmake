# Prints the output of a scenario that must crash; the test's pass regex checks the text.
execute_process(COMMAND "${scenario}" RESULT_VARIABLE exit_code
  OUTPUT_VARIABLE output ERROR_VARIABLE output)
message("${output}")
if(exit_code STREQUAL "0" OR exit_code STREQUAL "1")
  message(FATAL_ERROR "scenario did not crash, exit code '${exit_code}'")
endif()
