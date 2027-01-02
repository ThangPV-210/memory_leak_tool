# Release builds keep a PDB too, so reports resolve file(line) in both configs.
function(keep_pdb target)
  set_target_properties(${target} PROPERTIES
    MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
  target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
endfunction()

# Builds the target with /MT, or /MTd in Debug.
function(use_static_crt target)
  set_target_properties(${target} PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  # mlt_lifetime is built with /MD, as a user of the package would link it.
  target_link_options(${target} PRIVATE /IGNORE:4098)
endfunction()

# Stops at arguments that execute_process in check_exit_code.cmake would not pass on unchanged.
function(check_exe_argument argument)
  set(keywords NAME COMMAND WORKING_DIRECTORY TIMEOUT RESULT_VARIABLE RESULTS_VARIABLE
    OUTPUT_VARIABLE ERROR_VARIABLE INPUT_FILE OUTPUT_FILE ERROR_FILE OUTPUT_QUIET ERROR_QUIET
    COMMAND_ECHO ECHO_OUTPUT_VARIABLE ECHO_ERROR_VARIABLE
    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_STRIP_TRAILING_WHITESPACE ENCODING COMMAND_ERROR_IS_FATAL)
  string(REGEX REPLACE "[^[]" "" opening "${argument}")
  string(REGEX REPLACE "[^]]" "" closing "${argument}")
  string(LENGTH "${opening}" opening_count)
  string(LENGTH "${closing}" closing_count)
  if("${argument}" STREQUAL "" OR "${argument}" MATCHES "[;]|[$]<SEMICOLON>|[\\]$"
     OR NOT opening_count EQUAL closing_count OR argument IN_LIST keywords)
    message(FATAL_ERROR "add_exe_test cannot pass the argument '${argument}' to the program")
  endif()
endfunction()

# Adds a test that runs an exe target and fails unless it exits with 0.
# Use it in place of add_test, because a pass regex makes CTest ignore the exit code.
# The test must not depend on the order between stdout and stderr, see check_exit_code.cmake.
function(add_exe_test)
  set(is_argument FALSE)
  math(EXPR last_index "${ARGC} - 1")
  foreach(index RANGE ${last_index})
    set(argument "${ARGV${index}}")
    if(argument STREQUAL "CONFIGURATIONS")
      set(is_argument FALSE)
    elseif(is_argument)
      check_exe_argument("${argument}")
    elseif(argument STREQUAL "COMMAND")
      set(is_argument TRUE)
    endif()
  endforeach()
  cmake_parse_arguments(PARSE_ARGV 0 test "" "NAME" "COMMAND;CONFIGURATIONS")
  if(test_CONFIGURATIONS)
    list(PREPEND test_CONFIGURATIONS CONFIGURATIONS)
  endif()
  list(POP_FRONT test_COMMAND target)
  add_test(NAME ${test_NAME}
    COMMAND ${CMAKE_COMMAND} -Dexpected_exit_code=0
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_exit_code.cmake
            -- $<TARGET_FILE:${target}> ${test_COMMAND}
    ${test_CONFIGURATIONS})
endfunction()

# Builds a scenario exe linked to mlt and passes when its output matches PASS_REGEX.
# Write [(] instead of \\( in regexes; \\( does not survive the trip into CTest.
# Write [;] for a semicolon; a plain one splits the regex and any one part then passes the test.
function(add_mlt_scenario name)
  cmake_parse_arguments(PARSE_ARGV 1 scenario "STATIC_CRT" "PASS_REGEX"
    "SOURCES;LIBRARIES;FAIL_REGEX;ENVIRONMENT;CONFIGURATIONS")
  set(target scenario_${name})
  add_executable(${target} ${scenario_SOURCES})
  # Init order follows the exe's import order (first reference), not the link line order.
  target_link_libraries(${target} PRIVATE ${scenario_LIBRARIES} mlt::mlt mlt_compile_options)
  keep_pdb(${target})
  if(scenario_STATIC_CRT)
    use_static_crt(${target})
  endif()

  set(fail_regex "SCENARIO FAIL")
  list(APPEND fail_regex ${scenario_FAIL_REGEX})
  add_exe_test(NAME component.${name} COMMAND ${target}
    CONFIGURATIONS ${scenario_CONFIGURATIONS})
  set_tests_properties(component.${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "${scenario_PASS_REGEX}"
    FAIL_REGULAR_EXPRESSION "${fail_regex}")
  if(scenario_ENVIRONMENT)
    set_tests_properties(component.${name} PROPERTIES ENVIRONMENT "${scenario_ENVIRONMENT}")
  endif()
endfunction()

# Full source path of a scenario file at a line, as the report's clickable location.
set(location "\n[A-Za-z]:[^\n]*[\\/]tests[\\/]component[\\/]")
string(ASCII 27 escape)

add_mlt_scenario(no_leak SOURCES no_leak.cpp
  PASS_REGEX "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\nSummary: .*SCENARIO OK")
add_mlt_scenario(single_leak SOURCES single_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}single_leak.cpp[(]5[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n    single_leak.cpp[(]5[)] main\n.*SCENARIO OK")
add_mlt_scenario(loop_leak SOURCES loop_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 5 blocks, 80 bytes ====${location}loop_leak.cpp[(]5[)]: warning MLT001: 80 bytes in 5 blocks [(]16 B each[)]\n    loop_leak.cpp[(]5[)] main\n.*SCENARIO OK")
add_mlt_scenario(same_call_other_path SOURCES same_call_other_path.cpp
  PASS_REGEX "==== mlt: 2 leak groups, 8 blocks, 128 bytes ====[^=]*80 bytes in 5 blocks [(]16 B each[)]\n[^\n]* leak_block <- [^\n]*run_path<1>[^=]*48 bytes in 3 blocks [(]16 B each[)]\n[^\n]* leak_block <- [^\n]*run_path<2>.*SCENARIO OK")
add_mlt_scenario(realloc_leak SOURCES realloc_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====${location}realloc_leak.cpp[(]7[)]: warning MLT001: 48 bytes in 1 blocks [(]48 B each[)]\n    realloc_leak.cpp[(]7[)] main\n.*SCENARIO OK")
add_mlt_scenario(calloc_leak SOURCES calloc_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 100 bytes ====${location}calloc_leak.cpp[(]5[)]: warning MLT001: 100 bytes in 1 blocks [(]100 B each[)]\n    calloc_leak.cpp[(]5[)] main\n.*SCENARIO OK")
add_mlt_scenario(stack_depth_zero SOURCES loop_leak.cpp ENVIRONMENT "MLT_OPTIONS=stack_depth=0"
  PASS_REGEX "stack_depth=0,.*==== mlt: 1 leak groups, 5 blocks, 80 bytes ====\nmlt : warning MLT001: 80 bytes in 5 blocks [(]16 B each[)]\n    [(]unknown stack[)]\n.*SCENARIO OK")
add_mlt_scenario(option_errors SOURCES no_leak.cpp ENVIRONMENT "MLT_OPTIONS=quiet=1 :colour=1:stack_depth"
  PASS_REGEX "invalid value '1 ' for 'quiet'\n.*unknown option 'colour'\n.*missing '=' in 'stack_depth'\n.*SCENARIO OK")
add_mlt_scenario(force_link SOURCES force_link.cpp PASS_REGEX "SCENARIO OK")
add_mlt_scenario(nested_leak SOURCES nested_leak.cpp
  PASS_REGEX "${location}nested_leak.cpp[(]5[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    nested_leak.cpp[(]5[)] make_values <- nested_leak.cpp[(]8[)] main\n.*SCENARIO OK")
add_mlt_scenario(max_groups SOURCES multi_leak.cpp ENVIRONMENT "MLT_OPTIONS=max_groups=2"
  PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 112 bytes ====${location}multi_leak.cpp[(]5[)]: warning MLT001: 64 bytes[^\n]*\n    [^\n]*${location}multi_leak.cpp[(]6[)]: warning MLT001: 32 bytes[^\n]*\n    [^\n]*\n[.][.][.] 1 more leak groups [(]16 bytes[)] not shown[;] raise max_groups to list them\nSummary: .*SCENARIO OK")
# min_bytes hides the groups with a smaller total from the list, but not from the totals.
function(hidden_by_min_bytes out groups blocks bytes)
  set(${out} "[.][.][.] ${groups} more leak groups [(]${blocks} blocks, ${bytes} bytes[)] below min_bytes not shown\n" PARENT_SCOPE)
endfunction()
function(add_min_bytes_test name scenario options pass_regex)
  add_exe_test(NAME component.${name} COMMAND scenario_${scenario})
  set_tests_properties(component.${name} PROPERTIES ENVIRONMENT "MLT_OPTIONS=${options}"
    PASS_REGULAR_EXPRESSION "${pass_regex}" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;${ARGN}")
endfunction()
set(multi_leak_header "==== mlt: 3 leak groups, 3 blocks, 112 bytes ====")
set(multi_leak_64 "${location}multi_leak.cpp[(]5[)]: warning MLT001: 64 bytes in 1 blocks [(]64 B each[)]")
set(multi_leak_32 "${location}multi_leak.cpp[(]6[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]")
hidden_by_min_bytes(smallest_hidden 1 1 16)
hidden_by_min_bytes(all_hidden 3 3 112)
add_min_bytes_test(min_bytes max_groups "min_bytes=32"
  "${multi_leak_header}${multi_leak_64}\n    [^\n]*${multi_leak_32}\n    [^\n]*\n${smallest_hidden}Summary: 112 bytes leaked")
add_min_bytes_test(min_bytes_hides_all max_groups "min_bytes=65"
  "${multi_leak_header}\n${all_hidden}Summary: 112 bytes leaked" "MLT001")
add_min_bytes_test(min_bytes_max_groups max_groups "min_bytes=32:max_groups=1"
  "${multi_leak_header}${multi_leak_64}\n    [^\n]*\n[.][.][.] 1 more leak groups [(]32 bytes[)] not shown[;] raise max_groups to list them\n${smallest_hidden}Summary: 112 bytes leaked")
# The exit report comes second, in the same form.
string(REPLACE "\n[A-Za-z]" "[A-Za-z]" multi_leak_first "${multi_leak_64}")
set(multi_leak_lines "${multi_leak_first}${multi_leak_32}\n${smallest_hidden}")
add_min_bytes_test(min_bytes_msbuild max_groups "min_bytes=32:report=msbuild"
  "^${multi_leak_lines}(crt: [^\n]*\n)?SCENARIO OK\n${multi_leak_lines}$")
# The limit is for the whole group: five blocks of 16 bytes.
hidden_by_min_bytes(loop_hidden 1 5 80)
add_min_bytes_test(min_bytes_group_total loop_leak "min_bytes=80"
  "${location}loop_leak.cpp[(]5[)]: warning MLT001: 80 bytes in 5 blocks " "below min_bytes")
add_min_bytes_test(min_bytes_hides_group loop_leak "min_bytes=81"
  "==== mlt: 1 leak groups, 5 blocks, 80 bytes ====\n${loop_hidden}Summary: 80 bytes leaked" "MLT001")
add_mlt_scenario(msbuild_report SOURCES single_leak.cpp ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGEX "^[A-Za-z]:[^\n]*single_leak.cpp[(]5[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n(crt: [^\n]*\n)?SCENARIO OK\n"
  FAIL_REGEX "====" "Summary:" "single_leak.cpp[(]5[)] main")
add_mlt_scenario(color_always SOURCES single_leak.cpp ENVIRONMENT "MLT_OPTIONS=color=1"
  PASS_REGEX "${escape}[[]1m==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${escape}[[]0m${location}single_leak.cpp[(]5[)]: ${escape}[[]33mwarning MLT001${escape}[[]0m: 32 bytes")
add_mlt_scenario(exit_report SOURCES exit_report.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}exit_report.cpp[(]13[)]: warning MLT001: 24 bytes in 1 blocks"
  FAIL_REGEX "report has no symbols")
add_mlt_scenario(exit_fallback SOURCES exit_fallback.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] process ended without running atexit[;] report has no symbols\n.*==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\nmlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    scenario_exit_fallback.exe[+]0x")
# Without symbols, report=msbuild drops the same lines as with them, and a clean program has none.
add_exe_test(NAME component.exit_fallback_msbuild COMMAND scenario_exit_fallback)
add_exe_test(NAME component.exit_fallback_msbuild_clean COMMAND scenario_exit_fallback no_leak)
set(no_atexit_notice "[[]mlt[]] process ended without running atexit[;] report has no symbols\n")
set_tests_properties(component.exit_fallback_msbuild PROPERTIES
  PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${no_atexit_notice}mlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n$")
set_tests_properties(component.exit_fallback_msbuild_clean PROPERTIES
  PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${no_atexit_notice}$")
set_tests_properties(component.exit_fallback_msbuild component.exit_fallback_msbuild_clean PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
hidden_by_min_bytes(fallback_hidden 1 1 24)
add_min_bytes_test(exit_fallback_min_bytes exit_fallback "min_bytes=25"
  "${no_atexit_notice}[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n${fallback_hidden}Summary: 24 bytes leaked" "MLT001")
add_min_bytes_test(exit_fallback_min_bytes_msbuild exit_fallback "min_bytes=25:report=msbuild"
  "^SCENARIO OK\n${no_atexit_notice}${fallback_hidden}$")

# Plugin host that loads mlt.dll at runtime; the wrapper also checks the exit code.
# Its exe has no exit hook, so mlt prints the raw report at process exit.
add_library(unload_plugin SHARED unload_plugin.cpp)
target_link_libraries(unload_plugin PRIVATE mlt_compile_options)
add_executable(scenario_dynamic_unload dynamic_unload.cpp)
target_link_libraries(scenario_dynamic_unload PRIVATE mlt_compile_options)
add_dependencies(scenario_dynamic_unload mlt unload_plugin)
add_test(NAME component.dynamic_unload
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_dynamic_unload>
          "-Dexit_message=no exit hook in the exe"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
target_include_directories(scenario_dynamic_unload PRIVATE ${PROJECT_SOURCE_DIR}/src)
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set_tests_properties(component.dynamic_unload PROPERTIES
  PASS_REGULAR_EXPRESSION "\nmlt : error MLT003: mismatched free of 0x[0-9a-f]+ [(]24 B from new[^\n]*, freed with delete[[][]][)]\n"
  FAIL_REGULAR_EXPRESSION "CMake Error")
# A plugin loaded after mlt.dll is hooked too, and its leak keeps the name once it is unloaded.
add_test(NAME component.dynamic_unload_late
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_dynamic_unload> -Dscenario_argument=late
          "-Dexit_message=no exit hook in the exe"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set(late_unload_report "[[]mlt[]] active: [^\n]*hooked 2 modules\n==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\nmlt : warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    unload_plugin.dll[+]0x[0-9a-f]+ <- [^\n]*\nmlt : error MLT003: mismatched free of 0x[0-9a-f]+ [(]24 B from new[^\n]*, freed with delete[[][]][)]\n")
set_tests_properties(component.dynamic_unload_late PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_unload_report}"
  FAIL_REGULAR_EXPRESSION "CMake Error;could not hook;partly off")

# Printed once per report, right after the banner, when a DLL without hooks weakens MLT003.
set(mismatch_notice "[[]mlt[]] MLT003 is partly off: the program has loaded a DLL that mlt does not track, [^\n]*\n")
# Under ACG the plugin's executable IAT page cannot be patched, so mlt skips it and says so.
add_executable(scenario_acg_skip acg_skip.cpp)
target_link_libraries(scenario_acg_skip PRIVATE mlt_compile_options)
add_dependencies(scenario_acg_skip mlt unload_plugin)
add_test(NAME component.acg_skip
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_acg_skip>
          "-Dexit_message=Windows does not let mlt patch NtTerminateProcess"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set_tests_properties(component.acg_skip PROPERTIES
  PASS_REGULAR_EXPRESSION "\n[[]mlt[]] could not hook [A-Za-z]:[^\n]*[\\/]unload_plugin[.]dll\n(.*\n)?[[]mlt[]] Windows does not let mlt patch NtTerminateProcess[;] the exit report can be lost\n[[]mlt[]] no exit hook in the exe[^\n]*\n[[]mlt[]] active: [^\n]*\n${mismatch_notice}==== mlt: [^\n]* bytes [(]incomplete[)] ====\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;(double|mismatched|invalid) free")
target_include_directories(scenario_acg_skip PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_test(NAME component.acg_skip_late
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_acg_skip> -Dscenario_argument=late
          "-Dexit_message=Windows does not let mlt patch NtTerminateProcess"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.acg_skip_late PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_unload_report}"
  FAIL_REGULAR_EXPRESSION "CMake Error;could not hook;partly off")

# A plugin global frees its 48 B block in its destructor, after the exe's exit report point.
# The exe imports the plugin before mlt.dll, so the exit report waits for its destructors.
# Only the real leaks remain: 40 B kept by the plugin and 24 B in the exe.
add_library(global_plugin SHARED global_plugin.cpp)
target_link_libraries(global_plugin PRIVATE mlt_compile_options)
keep_pdb(global_plugin)
add_mlt_scenario(dll_global_exit SOURCES dll_global_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[(]s[)] to finish their destructors\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- dll_global_exit.cpp[(]9[)] main${location}dll_global_exit.cpp[(]10[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    dll_global_exit.cpp[(]10[)] main\nSummary: "
  FAIL_REGEX "48 bytes" "report has no symbols")
add_executable(scenario_dll_global_fallback dll_global_fallback.cpp)
target_link_libraries(scenario_dll_global_fallback PRIVATE mlt_compile_options)
add_dependencies(scenario_dll_global_fallback mlt global_plugin)
add_test(NAME component.dll_global_fallback
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_dll_global_fallback>
          "-Dexit_message=no exit hook in the exe"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set_tests_properties(component.dll_global_fallback PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====\nmlt : warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.dll[+]0x[0-9a-f]+ <- scenario_dll_global_fallback.exe[+]0x[^\n]*\nmlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    scenario_dll_global_fallback.exe[+]0x"
  FAIL_REGULAR_EXPRESSION "CMake Error;48 bytes")

# A mlt.dll in its own directory, built with one more definition.
get_target_property(mlt_sources mlt SOURCES)
get_target_property(mlt_source_dir mlt SOURCE_DIR)
get_target_property(mlt_libraries mlt LINK_LIBRARIES)
list(TRANSFORM mlt_sources PREPEND ${mlt_source_dir}/)
function(add_test_mlt name definition)
  add_library(mlt_${name} SHARED ${mlt_sources})
  target_include_directories(mlt_${name} PRIVATE ${PROJECT_SOURCE_DIR}/include)
  target_compile_definitions(mlt_${name} PRIVATE MLT_BUILDING_DLL ${definition})
  target_link_libraries(mlt_${name} PRIVATE ${mlt_libraries})
  set(directory ${CMAKE_CURRENT_BINARY_DIR}/${name}/$<CONFIG>)
  set_target_properties(mlt_${name} PROPERTIES OUTPUT_NAME mlt
    RUNTIME_OUTPUT_DIRECTORY ${directory} ARCHIVE_OUTPUT_DIRECTORY ${directory}
    PDB_OUTPUT_DIRECTORY ${directory})
  set(${name}_dir ${directory} PARENT_SCOPE)
endfunction()

# Without more room than for one module, mlt would hook the exe only and miss the leak of the DLL.
add_test_mlt(small_module_buffer MLT_FIRST_MODULE_CAPACITY=1)
add_library(small_buffer_plugin SHARED global_plugin.cpp)
target_link_libraries(small_buffer_plugin PRIVATE mlt_compile_options)
keep_pdb(small_buffer_plugin)
add_executable(scenario_small_module_buffer dll_global_exit.cpp)
target_link_libraries(scenario_small_module_buffer PRIVATE small_buffer_plugin mlt::mlt
  mlt_compile_options)
set_target_properties(scenario_small_module_buffer small_buffer_plugin PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${small_module_buffer_dir})
add_dependencies(scenario_small_module_buffer mlt_small_module_buffer)
add_test(NAME component.small_module_buffer
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_small_module_buffer>
          "-Dexit_message=exit report waits for 1 DLL"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.small_module_buffer PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks "
  FAIL_REGULAR_EXPRESSION "CMake Error;48 bytes")

# Too large to allocate: tracking stays off, and no report looks like one of a clean program.
add_test_mlt(no_module_memory MLT_FIRST_MODULE_CAPACITY=0x0100000000000000)
add_executable(scenario_no_module_memory no_module_memory.cpp)
target_link_libraries(scenario_no_module_memory PRIVATE mlt::mlt mlt_compile_options)
set_target_properties(scenario_no_module_memory PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${no_module_memory_dir})
add_dependencies(scenario_no_module_memory mlt_no_module_memory)
add_test(NAME component.no_module_memory
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_no_module_memory>
          -Dexpected_exit_code=3 -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.no_module_memory PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] init failed, leak tracking is off\n[[]mlt[]] inactive, nothing tracked\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;leak groups;active:")

# This DLL imports _execute_onexit_table but never runs it, so the exit report must not wait for it.
add_library(custom_entry_plugin SHARED custom_entry_plugin.cpp)
# Without the CRT startup nothing pulls in the CRT import libraries, so name them.
target_link_libraries(custom_entry_plugin PRIVATE mlt_compile_options
  $<IF:$<CONFIG:Debug>,ucrtd.lib,ucrt.lib> $<IF:$<CONFIG:Debug>,vcruntimed.lib,vcruntime.lib>)
target_link_options(custom_entry_plugin PRIVATE /ENTRY:custom_entry)
add_mlt_scenario(dll_custom_entry SOURCES dll_custom_entry.cpp LIBRARIES custom_entry_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}dll_custom_entry.cpp[(]13[)]: warning MLT001: 24 bytes in 1 blocks"
  FAIL_REGEX "exit report waits" "report has no symbols")

# With new mode 1 the CRT runs the new handler inside its malloc; a malloc there must not be tracked.
add_mlt_scenario(nested_crt_call SOURCES nested_crt_call.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}nested_crt_call.cpp[(]23[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n    nested_crt_call.cpp[(]23[)] main\n.*SCENARIO OK"
  FAIL_REGEX "48 bytes")

# Only the debug CRT calls back inside free; a free there is untracked like any other.
add_mlt_scenario(nested_crt_free SOURCES nested_crt_free.cpp CONFIGURATIONS Debug
  PASS_REGEX "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\nSummary: .*SCENARIO OK")

# The new handler calls exit() inside malloc; exe (64 B) and plugin (48 B) globals still free theirs.
add_mlt_scenario(new_handler_exit SOURCES new_handler_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[(]s[)] to finish their destructors\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- new_handler_exit.cpp[(]28[)] main${location}new_handler_exit.cpp[(]30[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    new_handler_exit.cpp[(]30[)] main\nSummary: "
  FAIL_REGEX "48 bytes" "64 bytes in" "report has no symbols")

# lock_holder.h keeps one block in every registry shard, so it must pick shards as registry.cpp does.
set(registry_code "")
foreach(registry_file registry.h registry.cpp)
  set(registry_source ${PROJECT_SOURCE_DIR}/src/runtime/${registry_file})
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${registry_source})
  file(READ ${registry_source} registry_part)
  string(APPEND registry_code "${registry_part}")
endforeach()
string(REGEX REPLACE "//[^\n]*" "" registry_code "${registry_code}")
string(FIND "${registry_code}" "hash = core::mix64(reinterpret_cast<std::uintptr_t>(ptr));" hash_position)
string(FIND "${registry_code}" "return shards[hash >> (64 - shard_bits)];" index_position)
if(NOT registry_code MATCHES "constexpr unsigned shard_bits = ([0-9]+);"
   OR hash_position EQUAL -1 OR index_position EQUAL -1)
  message(FATAL_ERROR "registry.cpp picks shards in a new way; update shard_of in lock_holder.h and this check")
endif()
set(registry_shard_bits ${CMAKE_MATCH_1})
function(use_lock_holder target)
  target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src)
  target_compile_definitions(${target} PRIVATE MLT_SHARD_BITS=${registry_shard_bits})
endfunction()

# watch_host takes the place of mlt_watch: it starts watch_app and checks the frames of its mlt.dll.
add_executable(watch_host watch_host.cpp)
target_link_libraries(watch_host PRIVATE mlt_watch_core mlt_compile_options)
add_executable(scenario_watch_app watch_app.cpp exit_timer.cpp)
target_link_libraries(scenario_watch_app PRIVATE mlt::mlt mlt_compile_options)
use_lock_holder(scenario_watch_app)
keep_pdb(scenario_watch_app)
function(add_watch_test name app_mode app_ms pass_regex)
  add_exe_test(NAME component.watch_${name}
    COMMAND watch_host ${name} $<TARGET_FILE:scenario_watch_app> ${app_mode} ${app_ms})
  # A pass regex makes CTest ignore the exit code, but HOST OK comes last and only without a failure.
  set_tests_properties(component.watch_${name} PROPERTIES TIMEOUT 120
    PASS_REGULAR_EXPRESSION "${pass_regex}" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;HOST FAIL")
endfunction()
set(watch_app_report "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, [^\n]*\n[^\n]*[\\/]watch_app.cpp[(][0-9]+[)]: warning MLT001: .*\nSummary: [^\n]*\n")
add_watch_test(frames grow 1500 "${watch_app_report}HOST OK\n")
add_watch_test(reader_gone grow 800 "${watch_app_report}HOST OK\n")
add_watch_test(reader_stuck grow 1500 "${watch_app_report}HOST OK\n")
add_watch_test(locked_shard locked_shard 1500 "SCENARIO OK\nHOST OK\n")
add_watch_test(stuck_exit_time timed_exit 1000 "${watch_app_report}the shortest exit took [0-9]+ ms\nHOST OK\n")
add_watch_test(idle grow 300 "${watch_app_report}HOST OK\n")
add_watch_test(child child 300 "${watch_app_report}${watch_app_report}HOST OK\n")
set_property(TEST component.watch_child APPEND PROPERTY FAIL_REGULAR_EXPRESSION "cannot reach")
# These stop the thread of mlt.dll before the program ends.
set(watch_early_report "[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, .*\nSummary: [^\n]*\nSCENARIO OK\nHOST OK\n")
add_watch_test(stop_suspended stop_suspended 300 "${watch_early_report}")
add_watch_test(stop_writing stop_writing 1500 "${watch_early_report}")
# The main thread ends first, so Windows would end the program with the thread of mlt.dll.
set(watch_last_thread_report "SCENARIO OK\n[[]mlt[]] process ended without running atexit[;] report has no symbols\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, .*\nSummary: [^\n]*\nHOST OK\n")
add_watch_test(last_thread last_thread 500 "${watch_last_thread_report}")
add_watch_test(last_thread_stuck last_thread 1500 "${watch_last_thread_report}")
add_executable(scenario_watch_no_memory watch_no_memory.cpp)
target_link_libraries(scenario_watch_no_memory PRIVATE mlt::mlt mlt_compile_options)
foreach(frame hello scan)
  add_exe_test(NAME component.watch_no_memory_${frame}
    COMMAND watch_host no_memory_${frame} $<TARGET_FILE:scenario_watch_no_memory> ${frame})
  set_tests_properties(component.watch_no_memory_${frame} PROPERTIES
    PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] active: .* 24 bytes in 1 blocks .*\nSummary: [^\n]*\nHOST OK\n"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;HOST FAIL")
endforeach()
# The thread of mlt.dll runs the constructors of these thread_local objects too.
add_library(thread_local_plugin SHARED thread_local_plugin.cpp)
target_link_libraries(thread_local_plugin PRIVATE mlt_compile_options)
foreach(suffix "" _dll)
  add_executable(scenario_watch_thread_local${suffix} watch_thread_local.cpp)
  target_link_libraries(scenario_watch_thread_local${suffix} PRIVATE thread_local_plugin mlt::mlt
    mlt_compile_options)
endforeach()
target_compile_definitions(scenario_watch_thread_local_dll PRIVATE ONLY_DLL_BLOCK)
foreach(way return exit ExitThread)
  # When the last thread of a program ends, the CRT crashes in such a destructor of the exe, with or
  # without mlt.
  set(suffix "")
  set(round_count 50)
  if(way STREQUAL ExitThread)
    set(suffix _dll)
    # Lasts up to a minute, see program_threads.h.
    set(round_count 1)
  endif()
  add_exe_test(NAME component.watch_thread_local_${way}
    COMMAND watch_host no_leak_${round_count} $<TARGET_FILE:scenario_watch_thread_local${suffix}> ${way})
  set_tests_properties(component.watch_thread_local_${way} PROPERTIES TIMEOUT 180
    PASS_REGULAR_EXPRESSION "${round_count} runs, 0 without a whole report\nHOST OK\n"
    FAIL_REGULAR_EXPRESSION "HOST FAIL")
endforeach()
# Each way to end the process, in the middle of a scan.
add_executable(scenario_watch_exit watch_exit.cpp)
target_link_libraries(scenario_watch_exit PRIVATE global_plugin mlt::mlt mlt_compile_options winmm)
keep_pdb(scenario_watch_exit)
foreach(way return exit _exit ExitProcess)
  add_exe_test(NAME component.watch_exit_by_${way}
    COMMAND watch_host 50 $<TARGET_FILE:scenario_watch_exit> ${way})
  set_tests_properties(component.watch_exit_by_${way} PROPERTIES
    PASS_REGULAR_EXPRESSION "50 runs, 0 without a whole report\nHOST OK\n"
    FAIL_REGULAR_EXPRESSION "HOST FAIL")
endforeach()
add_exe_test(NAME component.watch_not_requested COMMAND scenario_watch_app unwatched)
set_tests_properties(component.watch_not_requested PROPERTIES
  PASS_REGULAR_EXPRESSION "^${watch_app_report}$" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_exe_test(NAME component.watch_no_pipe COMMAND scenario_watch_app unwatched)
set_tests_properties(component.watch_no_pipe PROPERTIES
  ENVIRONMENT "MLT_WATCH_PIPE=mlt_watch_test_without_pipe"
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] cannot reach mlt_watch, so it does not follow this program\n${watch_app_report}$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_test(NAME component.watch_file_name
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_watch_app>
          -Ddirectory=${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/watch_file_name.cmake)
set_tests_properties(component.watch_file_name PROPERTIES
  PASS_REGULAR_EXPRESSION "FILE OK\n$" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
# mlt.dll is loaded at runtime here, so nothing starts the thread for mlt_watch.
add_exe_test(NAME component.watch_late_load COMMAND scenario_dynamic_unload)
set_tests_properties(component.watch_late_load PROPERTIES
  ENVIRONMENT "MLT_WATCH_PIPE=mlt_watch_test_without_pipe"
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] mlt_watch cannot follow this program: the exe must link mlt and load mlt.dll when it starts\n(.*\n)?SCENARIO OK\n.*\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")

# Runs mlt_watch itself with short intervals; the wrapper checks its exit code and its lines.
add_executable(scenario_watch_growth watch_growth.cpp)
target_link_libraries(scenario_watch_growth PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_watch_growth)
function(add_mlt_watch_test name)
  cmake_parse_arguments(PARSE_ARGV 1 watch "" "EXIT_CODE;EXPECTED;REJECTED;OUT_FILE" "COMMAND")
  list(JOIN watch_COMMAND "|" command)
  add_test(NAME component.mlt_watch_${name}
    COMMAND ${CMAKE_COMMAND} "-Dcommand=$<TARGET_FILE:mlt_watch>|${command}"
            -Dexpected_exit_code=${watch_EXIT_CODE} "-Dexpected=${watch_EXPECTED}"
            "-Drejected=${watch_REJECTED}" "-Dout_file=${watch_OUT_FILE}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_mlt_watch.cmake)
endfunction()
set(growth_app $<TARGET_FILE:scenario_watch_growth>)
set(watch_clock "[[]mlt watch [0-9][0-9]:[0-9][0-9][]]")
set(leak_line "[A-Za-z]:[^\n]*[\\/]watch_growth.cpp[(]18[)]: ")
set(leak_growth "[+][0-9,]+ blocks, [+][0-9,]+ bytes over 9 scans [(][0-9.]+ s[)], now [0-9,]+ blocks, [0-9,]+ bytes\n    watch_growth.cpp[(]18[)] [^\n]*leak_block <- watch_growth.cpp[(][0-9]+[)] main\n")
set(growth_out_file ${CMAKE_CURRENT_BINARY_DIR}/mlt_watch_$<CONFIG>.txt)
add_mlt_watch_test(growth EXIT_CODE 1 OUT_FILE ${growth_out_file}
  COMMAND --interval-ms 200 --fail-on-growth --out ${growth_out_file} ${growth_app} leak 3000 0
  EXPECTED "${watch_clock} not enough data yet: scan 1 of the 10 needed\n.*${watch_clock} 1 growing leak\n${leak_line}warning MLT006: ${leak_growth}.*[[]mlt watch[]] summary: 1 growing leak in the last of [0-9]+ scans\n${leak_line}warning MLT006: still growing: ${leak_growth}[[]mlt watch[]] last totals: "
  REJECTED "MLT006[^\n]*\n[^\n]*(fill_cache|make_steady_blocks)|before the program reported")
add_mlt_watch_test(no_growth EXIT_CODE 0
  COMMAND --interval-ms 200 --fail-on-growth ${growth_app} cache 3000 0
  EXPECTED "${watch_clock} no growing leaks\n.*[[]mlt watch[]] summary: no growing leaks in the last of [0-9]+ scans\n"
  REJECTED "MLT006")
add_mlt_watch_test(program_code EXIT_CODE 7
  COMMAND --interval-ms 200 --fail-on-growth ${growth_app} leak 3000 7
  EXPECTED "summary: 1 growing leak")
add_mlt_watch_test(growth_allowed EXIT_CODE 0
  COMMAND --interval-ms 200 ${growth_app} leak 3000 0
  EXPECTED "summary: 1 growing leak")
add_mlt_watch_test(too_short EXIT_CODE 0
  COMMAND --interval-ms 200 --fail-on-growth ${growth_app} leak 500 0
  EXPECTED "summary: not enough data, the program ended after [0-3] scans? of the 10 needed"
  REJECTED "no growing leaks")
add_mlt_watch_test(locked_shard EXIT_CODE 0
  COMMAND --interval-ms 200 $<TARGET_FILE:scenario_watch_app> locked_shard 1500
  EXPECTED "${watch_clock} [^\n]* [(]incomplete: 1 of 256 parts of the block list stayed locked[)]\n.*SCENARIO OK")
# The program as typed in a shell: relative, with a slash and no ".exe".
add_mlt_watch_test(typed_path EXIT_CODE 0
  COMMAND $<CONFIG>/$<TARGET_FILE_BASE_NAME:scenario_watch_growth> leak 200 0
  EXPECTED "summary: not enough data, ")
set_tests_properties(component.mlt_watch_typed_path PROPERTIES
  WORKING_DIRECTORY $<TARGET_FILE_DIR:scenario_watch_growth>/..)
add_mlt_watch_test(without_mlt EXIT_CODE 125 COMMAND ${CMAKE_COMMAND} -E true
  EXPECTED "[[]mlt watch[]] error: mlt never started in the program" REJECTED "no growing leaks")
add_mlt_watch_test(without_mlt_program_code EXIT_CODE 1 COMMAND ${CMAKE_COMMAND} -E false
  EXPECTED "[[]mlt watch[]] error: mlt never started in the program")
# Sends frames of its own in place of mlt.dll, 12 even scans and then what the test is about.
add_executable(watch_fake_app watch_fake_app.cpp)
target_link_libraries(watch_fake_app PRIVATE mlt_watch_core mlt_compile_options)
function(add_bad_data_test name exit_code app_mode app_exit_code error)
  add_mlt_watch_test(${name} EXIT_CODE ${exit_code}
    COMMAND --fail-on-growth $<TARGET_FILE:watch_fake_app> ${app_mode} ${app_exit_code}
    EXPECTED "no growing leaks\n[[]mlt watch[]] error: ${error}, so there is no result\n"
    REJECTED "summary")
endfunction()
set(unreadable "the program sent data that mlt_watch cannot read")
foreach(mode unknown_frame huge_frame short_stats cut_scan)
  add_bad_data_test(${mode} 125 ${mode} 0 "${unreadable}")
endforeach()
add_bad_data_test(unknown_frame_program_code 7 unknown_frame 7 "${unreadable}")
add_bad_data_test(closed_pipe 125 closed_pipe 0
  "the program stopped sending data while it still runs")
add_mlt_watch_test(no_exit_frame EXIT_CODE 0
  COMMAND --fail-on-growth $<TARGET_FILE:watch_fake_app> no_exit_frame 0
  EXPECTED "summary: no growing leaks in the last of 12 scans\n[[]mlt watch[]] last totals: 5 live blocks, [^\n]*\n[[]mlt watch[]] note: these numbers end before the program reported its exit\n"
  REJECTED "error")
# The 12 even scans give a result, the short scans after them do not.
function(add_lost_data_test name exit_code app_mode app_exit_code)
  cmake_parse_arguments(PARSE_ARGV 4 lost "" "EXPECTED;REJECTED" "OPTIONS")
  add_mlt_watch_test(${name} EXIT_CODE ${exit_code}
    COMMAND ${lost_OPTIONS} $<TARGET_FILE:watch_fake_app> ${app_mode} ${app_exit_code}
    EXPECTED "[[]mlt watch[]] summary: no result from the last ${lost_EXPECTED}"
    REJECTED "${lost_REJECTED}")
endfunction()
set(cannot_tell "[[]mlt watch[]] error: too many of the last scans were incomplete")
foreach(mode any_block_lost other_shards_lost)
  add_lost_data_test(${mode} 125 ${mode} 0 OPTIONS --fail-on-growth
    EXPECTED "28 scans. scan 12 had 0 growing leaks\n.*${cannot_tell}" REJECTED "in the last of")
endforeach()
add_lost_data_test(any_block_lost_program_code 7 any_block_lost 7 OPTIONS --fail-on-growth
  EXPECTED "28 scans" REJECTED "error")
add_lost_data_test(any_block_lost_allowed 0 any_block_lost 0
  EXPECTED "28 scans" REJECTED "error")
add_lost_data_test(one_short_scan 0 one_short_scan 0 OPTIONS --fail-on-growth
  EXPECTED "1 scan. scan 12 had 0 growing leaks\n" REJECTED "error")
add_lost_data_test(growth_then_any_block_lost 1 growth_then_any_block_lost 0
  OPTIONS --fail-on-growth
  EXPECTED "28 scans. scan 12 had 1 growing leak\n[^\n]*warning MLT006: still growing: [^\n]*, now 1,200 blocks, 19,200 bytes at scan 12\n"
  REJECTED "error")
add_mlt_watch_test(other_version EXIT_CODE 125
  COMMAND $<TARGET_FILE:watch_fake_app> other_version 0
  EXPECTED "[[]mlt watch[]] error: the mlt.dll of the program is of another version"
  REJECTED "summary")
set(handles_out_file ${CMAKE_CURRENT_BINARY_DIR}/mlt_watch_handles_$<CONFIG>.txt)
add_mlt_watch_test(out_file_not_inherited EXIT_CODE 0
  COMMAND --out ${handles_out_file} $<TARGET_FILE:watch_fake_app> list_files 0
  EXPECTED "FAKE APP: [0-9]+ files open\n" REJECTED "mlt_watch_handles_")
# A directory has the name of the program without ".exe".
set(twin_directory ${CMAKE_CURRENT_BINARY_DIR}/twin_$<CONFIG>)
add_custom_command(TARGET watch_fake_app POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory ${twin_directory}/app
  COMMAND ${CMAKE_COMMAND} -E copy $<TARGET_FILE:watch_fake_app> ${twin_directory}/app.exe)
add_mlt_watch_test(directory_beside_program EXIT_CODE 0
  COMMAND ${twin_directory}/app no_exit_frame 0 EXPECTED "summary: no growing leaks")
add_mlt_watch_test(no_program EXIT_CODE 125 COMMAND mlt_watch_test_no_such_program
  EXPECTED "[[]mlt watch[]] error: cannot run mlt_watch_test_no_such_program, Windows error 2\n")
add_mlt_watch_test(bad_option EXIT_CODE 125 COMMAND --interval 0 ${growth_app}
  EXPECTED "[[]mlt watch[]] error: invalid value '0' for --interval\nusage: ")
add_executable(watch_killer watch_killer.cpp)
target_link_libraries(watch_killer PRIVATE mlt_compile_options)
add_exe_test(NAME component.mlt_watch_killed
  COMMAND watch_killer kill $<TARGET_FILE:mlt_watch> $<TARGET_FILE:scenario_watch_app>)
add_exe_test(NAME component.mlt_watch_interrupted
  COMMAND watch_killer interrupt $<TARGET_FILE:mlt_watch> $<TARGET_FILE:scenario_watch_app>)
set_tests_properties(component.mlt_watch_killed component.mlt_watch_interrupted PROPERTIES
  PASS_REGULAR_EXPRESSION "KILLER OK" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;KILLER FAIL")

# ExitProcess kills a worker that holds an mlt lock, so the snapshot replaces the exit report.
# The plugin prints SCENARIO OK after its destructor malloced and freed through the orphaned lock.
# The plugin that imports mlt.dll detaches before it, the other one after it.
foreach(suffix "" _mlt_import)
  add_library(orphan_lock_plugin${suffix} SHARED orphan_lock_plugin.cpp)
  target_link_libraries(orphan_lock_plugin${suffix} PRIVATE mlt_compile_options)
  keep_pdb(orphan_lock_plugin${suffix})
  add_executable(scenario_orphan_lock_exit${suffix} orphan_lock_exit.cpp)
  target_link_libraries(scenario_orphan_lock_exit${suffix} PRIVATE orphan_lock_plugin${suffix}
    mlt::mlt mlt_compile_options)
  keep_pdb(scenario_orphan_lock_exit${suffix})
  use_lock_holder(scenario_orphan_lock_exit${suffix})
  foreach(lock depot shard)
    set(test_name component.orphan_${lock}_lock_exit${suffix})
    add_test(NAME ${test_name}
      COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_orphan_lock_exit${suffix}>
              -Dscenario_argument=${lock}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
    # A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 60
      PASS_REGULAR_EXPRESSION "^[[]mlt[]] a thread did not release an mlt lock in time[;] printing a snapshot [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: .*${location}orphan_lock_plugin.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks .*${location}orphan_lock_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: [^\n]*\nSCENARIO OK\n"
      FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;exit report skipped;exit report waits")
  endforeach()
endforeach()
target_compile_definitions(orphan_lock_plugin_mlt_import PRIVATE IMPORT_MLT)
target_link_libraries(orphan_lock_plugin_mlt_import PRIVATE mlt::mlt)
# The checks of a wrong delete and a wrong free also meet the orphaned lock.
add_library(orphan_lock_release_plugin SHARED orphan_lock_release_plugin.cpp)
target_link_libraries(orphan_lock_release_plugin PRIVATE mlt::new mlt::mlt mlt_compile_options)
keep_pdb(orphan_lock_release_plugin)
add_executable(scenario_orphan_lock_release orphan_lock_exit.cpp)
target_link_libraries(scenario_orphan_lock_release PRIVATE orphan_lock_release_plugin
  mlt::mlt mlt_compile_options)
keep_pdb(scenario_orphan_lock_release)
use_lock_holder(scenario_orphan_lock_release)
set(depot_test component.orphan_depot_lock_copy_stack)
set(shard_test component.orphan_shard_lock_find_block)
foreach(lock depot shard)
  add_test(NAME ${${lock}_test}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_orphan_lock_release>
            -Dscenario_argument=${lock}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
endforeach()
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set(orphan_snapshot "^[[]mlt[]] a thread did not release an mlt lock in time[;] printing a snapshot .*\nSummary: [^\n]*\n")
set_tests_properties(${depot_test} PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "${orphan_snapshot}[[]mlt[]] MLT003 [^\n]*\n[[]mlt[]] MLT004 [^\n]*\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
set_tests_properties(${shard_test} PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "${orphan_snapshot}([[]mlt[]] MLT003 [^\n]*\n)?[[]mlt[]] MLT004 [^\n]*\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
# A report over 1 MiB is cut in the snapshot, which must say so.
add_test(NAME component.large_snapshot_exit
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_orphan_lock_exit>
          -Dscenario_argument=large_report
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.large_snapshot_exit PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_OPTIONS=max_groups=0"
  PASS_REGULAR_EXPRESSION "\n[[]mlt[]] snapshot cut at its size limit[;] lower max_groups to fit it\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;\nSummary: ")

# The late report is formatted in memory first; it has no size limit and does without the memory.
foreach(argument large_late_report little_memory)
  add_exe_test(NAME component.${argument}_exit COMMAND scenario_orphan_lock_exit ${argument})
endforeach()
set_tests_properties(component.large_late_report_exit component.little_memory_exit PROPERTIES
  TIMEOUT 60 ENVIRONMENT "MLT_OPTIONS=max_groups=0"
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 4,098 leak groups, .*\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;snapshot;Summary: .*Summary: ")
# _exit takes a snapshot with every thread alive, but must not wait for a suspended one.
foreach(lock depot shard)
  add_exe_test(NAME component.suspended_${lock}_lock_exit
    COMMAND scenario_orphan_lock_exit ${lock} _exit)
  set_tests_properties(component.suspended_${lock}_lock_exit PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "[[]mlt[]] exit report skipped: a thread did not release an mlt lock in time\n"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;Summary: ")
endforeach()

# The exit gate keeps unjoined threads out of the CRT, so killing them costs no report.
# held_lock_exit also proves a held thread is released when the exiting thread waits for it.
foreach(name unjoined_thread_exit held_lock_exit stuck_thread_exit)
  add_executable(scenario_${name} ${name}.cpp)
  target_link_libraries(scenario_${name} PRIVATE global_plugin mlt::mlt mlt_compile_options)
  keep_pdb(scenario_${name})
endforeach()
# An exe destructor unloads the plugin while a live thread holds an mlt lock for a moment.
add_executable(scenario_delay_load_exit delay_load_exit.cpp)
target_link_libraries(scenario_delay_load_exit PRIVATE mlt::mlt delayimp mlt_compile_options)
target_link_options(scenario_delay_load_exit PRIVATE /DELAYLOAD:mlt.dll)
add_dependencies(scenario_delay_load_exit global_plugin)
keep_pdb(scenario_delay_load_exit)
use_lock_holder(scenario_delay_load_exit)
foreach(name unjoined_thread_exit held_lock_exit delay_load_exit)
  set(exit_message "exit report waits for 1 DLL")
  if(name STREQUAL delay_load_exit)
    set(exit_message "active: ")
  endif()
  add_test(NAME component.${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_${name}>
            "-Dexit_message=${exit_message}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  # A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*${location}${name}.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: "
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;printing a snapshot;exit report skipped;48 B each")
endforeach()
# FreeLibrary must not wait for a report that needs the loader lock; mlt.dll prints at its detach.
add_library(slow_unload_plugin SHARED slow_unload_plugin.cpp)
target_link_libraries(slow_unload_plugin PRIVATE mlt_compile_options)
keep_pdb(slow_unload_plugin)
# On a busy machine the exit report may come first; both reports must be there in any order.
set(unload_report "[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}slow_unload_plugin.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*${location}unload_during_report.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\n")
add_mlt_scenario(unload_during_report SOURCES unload_during_report.cpp LIBRARIES delayimp
  PASS_REGEX "^${unload_report}(SCENARIO OK\n${unload_report}|${unload_report}SCENARIO OK\n)$"
  FAIL_REGEX "printing a snapshot" "exit report skipped")
# Blocks that a static CRT keeps for itself are counted in one line, below the leaks.
set(crt_line "[[]mlt[]] [0-9,]+ blocks, [0-9,]+ bytes are held by the C runtime[;] not listed, MLT_OPTIONS=crt_blocks=1 lists them\n")
# Nothing hooks the exit of an /MT exe, so only there does the report still wait for the loader lock.
# The exe's CRT allocates a buffer for the output of the scenario, too late to look up its symbols.
string(REPLACE "2 leak groups, 2 blocks, 64 bytes" "(2 leak groups, 2 blocks, 64|3 leak groups, 3 blocks, 4,160) bytes" static_crt_report "${unload_report}")
string(REPLACE "\nSummary: " "\n(mlt : warning MLT001: 4,096 bytes in 1 blocks [(][^\n]*[)][;] may belong to the C runtime\n[^\n]*\n)?(${crt_line})?Summary: " static_crt_report "${static_crt_report}")
add_mlt_scenario(unload_during_report_static_crt STATIC_CRT SOURCES unload_during_report.cpp
  LIBRARIES delayimp
  PASS_REGEX "^${static_crt_report}(SCENARIO OK\n${static_crt_report}|${static_crt_report}SCENARIO OK\n)$"
  FAIL_REGEX "printing a snapshot" "exit report skipped")
foreach(name unload_during_report unload_during_report_static_crt)
  target_link_options(scenario_${name} PRIVATE /DELAYLOAD:mlt.dll)
  add_dependencies(scenario_${name} slow_unload_plugin)
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 30)
endforeach()
# Calls made past the exit point wait at the gate, also from _msize and from mlt::new.
# They wait less when the gate counts a hook of the exiting thread that is not there.
add_mlt_scenario(gate_holds_calls SOURCES gate_holds_calls.cpp LIBRARIES global_plugin mlt::new
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL.*\nSummary: "
  FAIL_REGEX "printing a snapshot")
set(no_symbols_end "[;] loading symbols now could hang, so the report has no symbols\n")
set(no_symbols_notice "[[]mlt[]] the exit handlers run without a call to exit that mlt hooks${no_symbols_end}")
set(in_handler_notice "[[]mlt[]] exit was called while exit handlers were running${no_symbols_end}")
# The gate must not wait for the exiting thread's own hook, which an unhooked exit leaves open.
add_mlt_scenario(unhooked_exit_in_hook SOURCES unhooked_exit_in_hook.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n${no_symbols_notice}[[]mlt[]] exit report waits for 1 DLL.*\nSummary: "
  FAIL_REGEX "printing a snapshot")
# A thread stuck in the CRT times the gate out; only the debug CRT needs the snapshot at once.
set(is_debug "$<CONFIG:Debug>")
add_test(NAME component.stuck_thread_exit
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_stuck_thread_exit>
          "-Dexit_message=$<IF:${is_debug},a thread is still inside a CRT call after 1 second; printing a snapshot,exit report waits for 1 DLL>"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.stuck_thread_exit PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*${location}stuck_thread_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: "
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;exit report skipped;$<IF:${is_debug},exit report waits,printing a snapshot;48 B each>")
# Without leaks the msbuild snapshot is empty, which is not a skipped report.
add_exe_test(NAME component.stuck_no_leak COMMAND scenario_stuck_thread_exit no_leak)
set_tests_properties(component.stuck_no_leak PROPERTIES TIMEOUT 30
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] $<IF:${is_debug},a thread is still inside a CRT call after 1 second[;] no leaks in the snapshot ,exit report waits for 1 DLL>[^\n]*\n$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;warning MLT001")

# Threads that die during the exit free thread_local blocks while they own the loader lock.
add_mlt_scenario(dying_threads_exit SOURCES dying_threads_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n")
set_tests_properties(component.dying_threads_exit PROPERTIES TIMEOUT 300)

# 8 threads make 1,000,000 blocks each and one thread keeps every 1000th; the last digits are std::thread's own blocks.
# No semicolon in the regex: CMake would split it into alternatives.
add_mlt_scenario(threads_leak SOURCES threads_leak.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1,000 blocks, 24,000 bytes ====${location}threads_leak.cpp[(]12[)]: warning MLT001: 24,000 bytes in 1,000 blocks [(]24 B each[)]\n    threads_leak.cpp[(]12[)] run_rounds[^\n]*\nSummary: 24,000 bytes leaked[^\n] peak about 2[34][.][0-9] KB [(]usually within 1[.]0 MB[)][^\n] 8,000,0[0-9][0-9] allocations\n.*SCENARIO OK")
# Error report lines: location, title, details and the frame in main, inlined or not.
set(clean_header "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====")
set(address "0x[0-9a-f]+")
function(expect_error out file line text)
  set(${out} "${${out}}${location}${file}[(]${line}[)]: error ${text}\n    ([^\n]* <- )?${file}[(]${line}[)] main" PARENT_SCOPE)
endfunction()

# One mismatch per line of main: trivial arrays, arrays with a cookie, both alignments, C calls.
function(expect_mismatch line size kind form)
  expect_error(mismatch_regex mismatch.cpp ${line}
    "MLT003: mismatched free of ${address} [(]${size} B from ${kind} at mismatch.cpp[(]${line}[)], freed with ${form}[)]")
  set(mismatch_regex "${mismatch_regex}" PARENT_SCOPE)
endfunction()
set(array "[[][]]")
set(mismatch_regex "${clean_header}")
expect_mismatch(32 32 "new${array}" "delete")
expect_mismatch(33 4 "new" "delete${array}")
expect_mismatch(34 24 "malloc" "delete")
expect_mismatch(35 4 "new" "free")
expect_mismatch(36 20 "new${array}" "delete")
expect_mismatch(37 32 "aligned new" "delete")
expect_mismatch(38 96 "aligned new${array}" "aligned delete")
expect_mismatch(39 40 "new${array}" "realloc")
expect_mismatch(41 32 "aligned new" "free")
expect_mismatch(42 48 "_aligned_malloc" "free")
expect_mismatch(45 16 "new${array}" "free")
add_mlt_scenario(mismatch SOURCES mismatch.cpp LIBRARIES mlt::new
  PASS_REGEX "${mismatch_regex}\nSummary: [^\n]* 11 errors\n.*SCENARIO OK")

# Only delete captures the stack of the first free; the C calls show the allocation instead.
set(double_free_regex "${clean_header}")
expect_error(double_free_regex double_free.cpp 9
  "MLT002: double free of ${address} [(]4 B, freed earlier at double_free.cpp[(]8[)][)]")
expect_error(double_free_regex double_free.cpp 14
  "MLT002: double free of ${address} [(]48 B, allocated at double_free.cpp[(]11[)][)]")
expect_error(double_free_regex double_free.cpp 19
  "MLT002: double free of ${address} [(]64 B, allocated at double_free.cpp[(]16[)][)]")
expect_error(double_free_regex double_free.cpp 24
  "MLT002: double free of ${address} [(]56 B, allocated at double_free.cpp[(]21[)][)]")
add_mlt_scenario(double_free SOURCES double_free.cpp LIBRARIES mlt::new
  PASS_REGEX "${double_free_regex}\nSummary: [^\n]* 4 errors\n.*SCENARIO OK")
add_mlt_scenario(error_no_stack SOURCES double_free.cpp LIBRARIES mlt::new
  ENVIRONMENT "MLT_OPTIONS=stack_depth=0"
  PASS_REGEX "\nmlt : error MLT002: double free of ${address} [(]4 B[)]\n    [(]unknown stack[)]\n.* 4 errors\n.*SCENARIO OK")

# Stack, global, inside a block, wild and near-null addresses, and a forged aligned header.
set(invalid_free_regex "${clean_header}")
foreach(line 22 23 24 25 26 27 28 31)
  expect_error(invalid_free_regex invalid_free.cpp ${line}
    "MLT004: invalid free of ${address} [(]not a live heap block[)]")
endforeach()
add_mlt_scenario(invalid_free SOURCES invalid_free.cpp LIBRARIES mlt::new
  PASS_REGEX "${invalid_free_regex}\nSummary: [^\n]* 8 errors\n.*SCENARIO OK")

# The raw line comes first and once per place; the report counts the repeats.
add_mlt_scenario(repeated_error SOURCES repeated_error.cpp LIBRARIES mlt::new
  PASS_REGEX "^[[]mlt[]] MLT002 double free of ${address} at scenario_repeated_error.exe[+]${address}\n[[]mlt[]] active: .*${location}repeated_error.cpp[(][0-9]+[)]: error MLT002: double free of ${address} [(]4 B, freed earlier at repeated_error.cpp[(][0-9]+[)][)], 3 times\n[^\n]*\nSummary: [^\n]* 3 errors\nSCENARIO OK"
  FAIL_REGEX "[[]mlt[]] MLT[^\n]*\n(.*\n)?[[]mlt[]] MLT" "[[]mlt[]] error")
add_mlt_scenario(msbuild_errors SOURCES repeated_error.cpp LIBRARIES mlt::new
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGEX "^[[]mlt[]] MLT002 [^\n]*${location}repeated_error.cpp[(][0-9]+[)]: error MLT002: double free of ${address} [(]4 B, freed earlier at repeated_error.cpp[(][0-9]+[)][)], 3 times\nSCENARIO OK"
  FAIL_REGEX "====" "Summary:" "[[]mlt[]] error")
# No exit report after a crash, so the raw line is all that is left.
add_executable(scenario_error_then_crash error_then_crash.cpp)
target_link_libraries(scenario_error_then_crash PRIVATE mlt::new mlt_compile_options)
add_test(NAME component.error_then_crash
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_error_then_crash>
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_crash_scenario.cmake)
set_tests_properties(component.error_then_crash PROPERTIES
  PASS_REGULAR_EXPRESSION "[[]mlt[]] MLT002 double free of ${address} at scenario_error_then_crash.exe[+]${address}\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO;====")
# Without mlt::new, a double free() is still caught; _Exit leads to the report without symbols.
add_mlt_scenario(error_fallback SOURCES error_fallback.cpp
  PASS_REGEX "SCENARIO OK\n.*${clean_header}\nmlt : error MLT002: double free of ${address} [(]48 B, allocated at scenario_error_fallback.exe[+]${address}[)]\n    scenario_error_fallback.exe[+]0x[^\n]*\nSummary: [^\n]* 1 errors")
add_exe_test(NAME component.error_fallback_msbuild COMMAND scenario_error_fallback)
set_tests_properties(component.error_fallback_msbuild PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n${no_atexit_notice}mlt : error MLT002: double free of ${address} [(]48 B, allocated at scenario_error_fallback.exe[+]${address}[)]\n$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# The plugin does not link mlt::new, so its new and delete must not look like mismatches.
add_library(boundary_plugin SHARED boundary_plugin.cpp)
target_link_libraries(boundary_plugin PRIVATE mlt_compile_options)
keep_pdb(boundary_plugin)
add_mlt_scenario(dll_boundary SOURCES dll_boundary.cpp LIBRARIES boundary_plugin mlt::new
  PASS_REGEX "hooked 2 modules\n${clean_header}\nSummary: [^\n]* 2 allocations\nSCENARIO OK"
  FAIL_REGEX "MLT00")

# Live blocks from calls mlt does not see are freed as usual, without an error.
add_mlt_scenario(untracked_free SOURCES untracked_free.cpp LIBRARIES mlt::new
  PASS_REGEX "${clean_header}\nSummary: [^\n]* 0 allocations\n(crt: [^\n]*\n)?SCENARIO OK"
  FAIL_REGEX "MLT00")
add_mlt_scenario(aligned_new SOURCES aligned_new.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 128 bytes ====${location}aligned_new.cpp[(]44[)]: warning MLT001: 128 bytes in 1 blocks [(]128 B each[)]\n    aligned_new.cpp[(]44[)] main\nSummary: [^\n]* 15 allocations\nSCENARIO OK"
  FAIL_REGEX "error MLT")
# The frames of operator new itself must not cost the stack any user frame.
foreach(stack_depth 16 64)
  math(EXPR caller_count "${stack_depth} - 1")
  string(REPEAT " <- new_stack_depth.cpp[(][0-9]+[)] allocate_at_depth" ${caller_count} callers)
  add_mlt_scenario(new_stack_depth_${stack_depth} SOURCES new_stack_depth.cpp LIBRARIES mlt::new
    ENVIRONMENT "MLT_OPTIONS=stack_depth=${stack_depth}"
    PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n[^\n]*\n    new_stack_depth.cpp[(]9[)] allocate_at_depth${callers}\nSummary: .*SCENARIO OK")
endforeach()
add_mlt_scenario(new_layer_disabled SOURCES aligned_new.cpp LIBRARIES mlt::new
  ENVIRONMENT "MLT_OPTIONS=enabled=0" PASS_REGEX "^[[]mlt[]] inactive, nothing tracked\nSCENARIO OK")
add_mlt_scenario(nothrow_huge SOURCES nothrow_huge.cpp LIBRARIES mlt::new
  PASS_REGEX "${clean_header}\nSummary: [^\n]* 0 allocations\nSCENARIO OK")
add_mlt_scenario(exception_leak SOURCES exception_leak.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====${location}exception_leak.cpp[(](5|15)[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    (exception_leak.cpp[(]5[)] load_values <- )?exception_leak.cpp[(]15[)] main\n.*SCENARIO OK")
add_mlt_scenario(virtual_dtor_leak SOURCES virtual_dtor_leak.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====${location}virtual_dtor_leak.cpp[(]18[)]: warning MLT001: 48 bytes in 1 blocks [(]48 B each[)]\n    ([^\n]* <- )?virtual_dtor_leak.cpp[(]18[)] main\n.*SCENARIO OK")
add_mlt_scenario(shared_ptr_cycle SOURCES shared_ptr_cycle.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}shared_ptr_cycle.cpp[(][0-9]+[)]: warning MLT001: 32 bytes in 1 blocks [^\n]*\n[^\n]*shared_ptr_cycle.cpp[(]12[)] main${location}shared_ptr_cycle.cpp[(][0-9]+[)]: warning MLT001: 32 bytes in 1 blocks [^\n]*\n[^\n]*shared_ptr_cycle.cpp[(]13[)] main\n.*SCENARIO OK")
add_mlt_scenario(global_ctor_leak SOURCES global_ctor_leak.cpp LIBRARIES mlt::new
  PASS_REGEX "SCENARIO OK\n.*==== mlt: 1 leak groups, 1 blocks, 72 bytes ====${location}global_ctor_leak.cpp[(](6|9)[)]: warning MLT001: 72 bytes in 1 blocks [(]72 B each[)]\n")

# Valid frees of blocks whose address still has the record of an earlier aligned block.
add_mlt_scenario(stale_record SOURCES stale_record.cpp
  PASS_REGEX "SCENARIO OK" FAIL_REGEX "MLT00[2-9]")
# The same with a record of an earlier malloc block, at the aligned block or at its base.
add_mlt_scenario(stale_base SOURCES stale_base.cpp
  PASS_REGEX "SCENARIO OK" FAIL_REGEX "MLT00[2-9]")
# Optimized, the plugin's own operator new jumps to malloc and hides that it is not the exe.
add_library(tail_call_plugin SHARED tail_call_plugin.cpp)
target_link_libraries(tail_call_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(tail_call_new SOURCES dll_boundary.cpp LIBRARIES tail_call_plugin mlt::new
  PASS_REGEX "hooked 2 modules\n${clean_header}\nSummary: [^\n]* 2 allocations\nSCENARIO OK"
  FAIL_REGEX "MLT00")
# Wrong addresses inside an array are skipped, even when the data looks like an array cookie.
add_mlt_scenario(inside_array SOURCES inside_array.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 4 leak groups, 4 blocks, 232 bytes ====\n.*inside_array.cpp[(]24[)]: error MLT004: .*inside_array.cpp[(]27[)]: error MLT004: .*inside_array.cpp[(]29[)]: error MLT004: .*inside_array.cpp[(]32[)]: error MLT004: [^\n]*\n[^\n]*\nSummary: [^\n]* 4 errors\n(crt: [^\n]*\n)?SCENARIO OK"
  FAIL_REGEX "MLT00[23]")
add_mlt_scenario(throwing_handler SOURCES throwing_handler.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 77 bytes ====\n.*SCENARIO OK")
add_mlt_scenario(ltcg_location SOURCES ltcg_location.cpp LIBRARIES mlt::new
  PASS_REGEX "${location}ltcg_location.cpp[(]4[)]: warning MLT001: 28 bytes in 1 blocks [(]28 B each[)]\n    ltcg_location.cpp[(]4[)] leak_numbers <- ltcg_location.cpp[(]9[)] main${location}ltcg_location.cpp[(]12[)]: error MLT002: double free of ${address} [(]4 B, freed earlier at ltcg_location.cpp[(]11[)][)]\n    ltcg_location.cpp[(]12[)] main\n.*SCENARIO OK")
target_compile_options(scenario_ltcg_location PRIVATE $<$<CONFIG:Release>:/GL>)
target_link_options(scenario_ltcg_location PRIVATE $<$<CONFIG:Release>:/LTCG>)
add_mlt_scenario(generated_code SOURCES generated_code.cpp LIBRARIES mlt::new
  PASS_REGEX "${clean_header}\nSummary: [^\n]* 1 allocations\nSCENARIO OK")
# Wrong _aligned_free calls with a header that looks valid, then delete on a cookie array.
set(aligned_header_regex "${clean_header}")
foreach(line 44 49)
  expect_error(aligned_header_regex aligned_header.cpp ${line}
    "MLT004: invalid free of ${address} [(]not a live heap block[)]")
endforeach()
expect_error(aligned_header_regex aligned_header.cpp 57
  "MLT004: invalid free of ${address} [(]not a live heap block[)]")
expect_error(aligned_header_regex aligned_header.cpp 58
  "MLT003: mismatched free of ${address} [(]96 B from aligned new${array} at aligned_header.cpp[(]54[)], freed with aligned delete[)]")
add_mlt_scenario(aligned_header SOURCES aligned_header.cpp LIBRARIES mlt::new
  PASS_REGEX "${aligned_header_regex}\nSummary: [^\n]* 4 errors\n.*SCENARIO OK")
# Unlike double_free, the memory has a new owner, whose block must survive.
set(aligned_free_twice_regex "${clean_header}")
foreach(line 93 94 "9[56]")
  string(APPEND aligned_free_twice_regex
    "${location}aligned_free_twice.cpp[(]${line}[)]: error MLT002: double free of ${address} [(]300 B, allocated at aligned_free_twice.cpp[(]52[)][)], 20 times\n[^\n]*")
endforeach()
add_mlt_scenario(aligned_free_twice SOURCES aligned_free_twice.cpp
  PASS_REGEX "${aligned_free_twice_regex}\nSummary: [^\n]* 60 errors\n.*SCENARIO OK"
  FAIL_REGEX "SCENARIO FAIL;MLT00[34]")
add_mlt_scenario(realloc_aligned SOURCES realloc_aligned.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====\n.*error MLT003: mismatched free of ${address} [(]247 B from _aligned_malloc at realloc_aligned.cpp[(]10[)], freed with realloc[)], 200 times\n.* 200 errors\n(crt: [^\n]*\n)?SCENARIO OK.*${clean_header}")
# Every CRT function that resizes a block, thousands of times each: no record of a freed block may stay
# behind. Each function lists the block it moved at its own line, by falling size.
set(resize_header "==== mlt: 20 leak groups, 30 blocks, [0-9,]+ bytes ====")
set(resize_family_regex "${resize_header}")
set(static_resize_regex "${resize_header}")
set(resized_kilobytes 300)
foreach(line 28 29 "3[23]" "3[67]" 38 40 42 44 "4[78]" "5[12]" "5[56]" "(59|60)")
  set(resized_line "${location}resize_family.cpp[(]${line}[)]: warning MLT001:")
  string(APPEND resize_family_regex "${resized_line} ${resized_kilobytes},000 bytes in 1 blocks [^\n]*\n[^\n]*")
  # From HeapAlloc, whose size counts what the CRT adds.
  string(APPEND static_resize_regex "${resized_line} [0-9,]+ bytes in 1 blocks [^\n]*\n[^\n]*")
  math(EXPR resized_kilobytes "${resized_kilobytes} - 1")
endforeach()
# A failed resize leaves the old size and stack, and _expand counts as a new call.
foreach(entry "68;192;8" "112;190;1" "114;170;1" "124;150;1" "68;96;4" "116;32;1" "105;27;1" "103;26;1")
  list(GET entry 0 line)
  list(GET entry 1 size)
  list(GET entry 2 block_count)
  string(APPEND resize_family_regex
    "${location}resize_family.cpp[(]${line}[)]: warning MLT001: ${size} bytes in ${block_count} blocks [^\n]*\n[^\n]*")
endforeach()
add_mlt_scenario(resize_family SOURCES resize_family.cpp
  PASS_REGEX "${resize_family_regex}\nSummary: [^\n]*\nSCENARIO OK" FAIL_REGEX "MLT00[2-9]")
add_mlt_scenario(resize_family_static_crt SOURCES resize_family.cpp STATIC_CRT
  PASS_REGEX "${static_resize_regex}.*\nSummary: [^\n]*\nSCENARIO OK" FAIL_REGEX "MLT00[2-9]")
foreach(target scenario_resize_family scenario_resize_family_static_crt)
  # Folding would give one line to functions that differ only in a _dbg name.
  target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/OPT:NOICF>)
endforeach()
# The same checks as for realloc, and the new record tells later checks how to free the block.
set(resize_errors_regex "${clean_header}")
function(expect_resize_mismatch line size kind origin_line form)
  expect_error(resize_errors_regex resize_errors.cpp ${line}
    "MLT003: mismatched free of ${address} [(]${size} B from ${kind} at resize_errors.cpp[(]${origin_line}[)], freed with ${form}[)]")
  set(resize_errors_regex "${resize_errors_regex}" PARENT_SCOPE)
endfunction()
expect_resize_mismatch(27 101 _aligned_malloc 26 realloc)
expect_resize_mismatch(30 102 malloc 29 _aligned_realloc)
expect_error(resize_errors_regex resize_errors.cpp 35
  "MLT002: double free of ${address} [(]103 B, allocated at resize_errors.cpp[(]33[)][)]")
expect_error(resize_errors_regex resize_errors.cpp 38
  "MLT002: double free of ${address} [(]104 B, allocated at resize_errors.cpp[(]36[)][)]")
expect_error(resize_errors_regex resize_errors.cpp 45
  "MLT004: invalid free of ${address} [(]not a live heap block[)]")
expect_resize_mismatch(50 106 _aligned_malloc 50 free)
expect_resize_mismatch(51 107 malloc 51 _aligned_free)
expect_resize_mismatch(52 108 _aligned_malloc 52 free)
add_mlt_scenario(resize_errors SOURCES resize_errors.cpp
  PASS_REGEX "${resize_errors_regex}\nSummary: [^\n]* 8 errors\n(crt: [^\n]*\n)?SCENARIO OK")
set_tests_properties(component.resize_errors PROPERTIES TIMEOUT 30)
add_mlt_scenario(layer_version SOURCES layer_version.cpp
  PASS_REGEX "^[[]mlt[]] mlt_new.cpp and mlt.dll have different versions[;] [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n.*SCENARIO OK"
  FAIL_REGEX "different versions.*different versions" "MLT00[2-9]")
target_include_directories(scenario_layer_version PRIVATE ${PROJECT_SOURCE_DIR}/src)

# The rest of the CRT's allocation functions: one leak each, then the same block freed.
add_executable(scenario_crt_alloc_family crt_alloc_family.cpp)
target_link_libraries(scenario_crt_alloc_family PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_crt_alloc_family)
# name in the scenario, line of the call, bytes; more arguments go to add_test
function(add_crt_alloc_tests name line size)
  set(test_name component.crt_alloc_${name})
  foreach(mode leak free)
    set(argument ${name})
    if(mode STREQUAL free)
      set(argument "${name}$<SEMICOLON>free")
    endif()
    add_test(NAME ${test_name}_${mode}
      COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_crt_alloc_family>
              "-Dscenario_argument=${argument}" -Dexit_message=active
              -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake ${ARGN})
  endforeach()
  # A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
  set_tests_properties(${test_name}_leak ${test_name}_free PROPERTIES TIMEOUT 30
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-9]")
  set_tests_properties(${test_name}_leak PROPERTIES PASS_REGULAR_EXPRESSION
    "==== mlt: 1 leak groups, 1 blocks, ${size} bytes ====${location}crt_alloc_family.cpp[(]${line}[)]: warning MLT001: ${size} bytes in 1 blocks [(]${size} B each[)]\n")
  set_tests_properties(${test_name}_free PROPERTIES
    PASS_REGULAR_EXPRESSION "${clean_header}\nSummary: ")
endfunction()
foreach(entry
    "recalloc;58;123" "expand;59;101" "aligned_realloc;60;102" "aligned_recalloc;61;105"
    "aligned_offset_malloc;62;106" "aligned_offset_realloc;64;107" "aligned_offset_recalloc;66;108"
    "strdup;67;12" "wcsdup;68;24" "mbsdup;69;7" "dupenv_s;33;13" "wdupenv_s;40;26")
  add_crt_alloc_tests(${entry})
endforeach()
# The release CRT has none of these.
foreach(entry
    "malloc_dbg;73;201" "calloc_dbg;74;202" "realloc_dbg;75;203" "recalloc_dbg;76;204"
    "expand_dbg;77;205" "aligned_malloc_dbg;78;206" "aligned_free_dbg;82;207"
    "aligned_realloc_dbg;86;208" "aligned_recalloc_dbg;88;209" "aligned_offset_malloc_dbg;89;210"
    "aligned_offset_realloc_dbg;94;211" "aligned_offset_recalloc_dbg;100;212" "strdup_dbg;103;16"
    "wcsdup_dbg;104;32" "mbsdup_dbg;105;7" "dupenv_s_dbg;46;13" "wdupenv_s_dbg;52;26")
  add_crt_alloc_tests(${entry} CONFIGURATIONS Debug)
endforeach()
# With _CRTDBG_MAP_ALLOC the debug build calls the _dbg functions for all of them.
add_executable(scenario_crtdbg_map_alloc crtdbg_map_alloc.cpp)
target_link_libraries(scenario_crtdbg_map_alloc PRIVATE mlt::new mlt::mlt mlt_compile_options)
keep_pdb(scenario_crtdbg_map_alloc)
add_test(NAME component.crtdbg_map_alloc
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_crtdbg_map_alloc>
          -Dexit_message=active -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.crtdbg_map_alloc PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "==== mlt: 1 leak groups, 1 blocks, 123 bytes ====${location}crtdbg_map_alloc.cpp[(]11[)]: warning MLT001: 123 bytes in 1 blocks [(]123 B each[)]\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-9]")
# Calls that fail, free or nest, blocks of the debug operator new, and blocks of type _CRT_BLOCK.
add_mlt_scenario(crt_alloc_edges SOURCES crt_alloc_edges.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 93 bytes ====${location}crt_alloc_edges.cpp[(]46[)]: warning MLT001: 32 bytes [^\n]*\n[^\n]*${location}crt_alloc_edges.cpp[(]43[)]: warning MLT001: 31 bytes [^\n]*\n[^\n]*${location}crt_alloc_edges.cpp[(]81[)]: warning MLT001: 30 bytes [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK"
  FAIL_REGEX "MLT00[2-9]")
set(crt_alloc_misuse_regex "${clean_header}")
expect_error(crt_alloc_misuse_regex crt_alloc_misuse.cpp 25
  "MLT003: mismatched free of ${address} [(]400 B from malloc at crt_alloc_misuse.cpp[(]24[)], freed with _aligned_realloc[)]")
expect_error(crt_alloc_misuse_regex crt_alloc_misuse.cpp 29
  "MLT003: mismatched free of ${address} [(]500 B from _aligned_malloc at crt_alloc_misuse.cpp[(]28[)], freed with realloc[)]")
expect_error(crt_alloc_misuse_regex crt_alloc_misuse.cpp 34
  "MLT002: double free of ${address} [(]600 B, allocated at crt_alloc_misuse.cpp[(]32[)][)]")
expect_error(crt_alloc_misuse_regex crt_alloc_misuse.cpp 38
  "MLT003: mismatched free of ${address} [(]5 B from malloc at crt_alloc_misuse.cpp[(]37[)], freed with delete[)]")
add_mlt_scenario(crt_alloc_misuse SOURCES crt_alloc_misuse.cpp LIBRARIES mlt::new
  PASS_REGEX "${crt_alloc_misuse_regex}\nSummary: [^\n]* 4 errors\n.*SCENARIO OK")
set_tests_properties(component.crt_alloc_edges component.crt_alloc_misuse PROPERTIES TIMEOUT 30)
# A block stays in every report while another thread resizes it with _expand.
set(expanded_block_header "==== mlt: 1 leak groups, 1 blocks, ")
add_mlt_scenario(expand_during_report SOURCES expand_during_report.cpp
  PASS_REGEX "${expanded_block_header}[23]00 bytes ====${location}expand_during_report.cpp[(][0-9]+[)]: warning MLT001: .*SCENARIO OK"
  FAIL_REGEX "mlt: 0 leak groups" "MLT00[2-9]")
add_mlt_scenario(expand_during_report_static_crt SOURCES expand_during_report.cpp STATIC_CRT
  PASS_REGEX "${expanded_block_header}[23]00 bytes ====${location}expand_during_report.cpp[(][0-9]+[)]: warning MLT001: .*SCENARIO OK"
  FAIL_REGEX "mlt: 0 leak groups" "MLT00[2-9]")
add_mlt_scenario(heap_resize_during_report_windows_dll SOURCES expand_during_report.cpp
  LIBRARIES windows_plugin
  PASS_REGEX "${expanded_block_header}[23]00 bytes ====${location}expand_during_report.cpp[(][0-9]+[)]: warning MLT001: .*SCENARIO OK"
  FAIL_REGEX "mlt: 0 leak groups" "MLT00[2-9]")
target_compile_definitions(scenario_heap_resize_during_report_windows_dll PRIVATE
  WITH_WINDOWS_PLUGIN)
set_tests_properties(component.expand_during_report component.expand_during_report_static_crt
  component.heap_resize_during_report_windows_dll PROPERTIES TIMEOUT 60)

# A text for each build type; the commas would split the generator expression.
function(by_config out debug_text release_text)
  string(REPLACE "," "$<COMMA>" debug_text "${debug_text}")
  string(REPLACE "," "$<COMMA>" release_text "${release_text}")
  set(${out} "$<IF:$<CONFIG:Debug>,${debug_text},${release_text}>" PARENT_SCOPE)
endfunction()
# The malloc of a static CRT is seen through the HeapAlloc of its module.
set(is_debug "$<CONFIG:Debug>")
set(static_crt_leak_report "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}single_leak.cpp[(]5[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n    single_leak.cpp[(]5[)] main\n${crt_line}Summary: [^\n]* allocations\n")
add_mlt_scenario(static_crt_leak SOURCES single_leak.cpp STATIC_CRT
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 1 modules\n${static_crt_leak_report}(crt: 1 blocks, 32 bytes\n)?SCENARIO OK\n[[]mlt[]] active: [^\n]*\n${static_crt_leak_report}$")
set(static_crt_leak_lines "[A-Za-z]:[^\n]*single_leak.cpp[(]5[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n${crt_line}")
add_mlt_scenario(static_crt_msbuild SOURCES single_leak.cpp STATIC_CRT
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGEX "^${static_crt_leak_lines}(crt: 1 blocks, 32 bytes\n)?SCENARIO OK\n${static_crt_leak_lines}$")
# With crt_blocks=1 they are listed as notes, which MSBuild does not count.
add_exe_test(NAME component.static_crt_listed COMMAND scenario_static_crt_leak)
set_tests_properties(component.static_crt_listed PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=crt_blocks=1"
  PASS_REGULAR_EXPRESSION "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}single_leak.cpp[(]5[)]: warning MLT001: 32 bytes [^\n]*\n[^\n]*\n[^\n]*: note: [0-9,]+ bytes in [0-9,]+ blocks [(][^\n]*[)][;] held by the C runtime\n.*\n[[]mlt[]] [0-9,]+ blocks, [0-9,]+ bytes are held by the C runtime[;] listed above as notes\nSummary: 32 bytes leaked"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT001: [^\n]*C runtime")
# Without symbols, a release CRT cannot be told from the program.
set(before_start_line "[[]mlt[]] [0-9,]+ blocks, [0-9,]+ bytes come from before the global constructors ran, and without symbols mlt cannot tell whose they are[;] not listed, MLT_OPTIONS=crt_blocks=1 lists them\n")
function(unsure_warning out module reason)
  set(${out} "mlt : warning MLT007: [A-Za-z]:[^\n]*[\\/]${module} appears to link the C runtime statically [(]/MT or /MTd[)] and ${reason}[;] [0-9,]+ listed blocks may belong to the C runtime\n" PARENT_SCOPE)
endfunction()
unsure_warning(warning scenario_static_crt_fallback.exe "this report has no symbols")
set(fallback_leak "mlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]")
set(fallback_frame "\n    scenario_static_crt_fallback.exe[+]0x")
by_config(fallback_report
  "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n${fallback_leak}${fallback_frame}[^\n]*\n${crt_line}Summary: "
  "${warning}==== [^\n]* ====\n(.*\n)?${fallback_leak}[;] may belong to the C runtime${fallback_frame}.*\n${before_start_line}Summary: ")
add_mlt_scenario(static_crt_fallback SOURCES exit_fallback.cpp STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] process ended without running atexit[;][^\n]*\n[[]mlt[]] active: [^\n]*\n${fallback_report}")
by_config(fallback_note "held by the C runtime" "from before the global constructors ran")
add_exe_test(NAME component.static_crt_fallback_listed COMMAND scenario_static_crt_fallback)
set_tests_properties(component.static_crt_fallback_listed PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=crt_blocks=1"
  PASS_REGULAR_EXPRESSION "\n${fallback_leak}[^\n]*\n.*\nmlt : note: [0-9,]+ bytes in [0-9,]+ blocks [(][^\n]*[)][;] ${fallback_note}\n    [^\n]*\n.*[;] listed above as notes\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT001: [^\n]*${fallback_note}")

# min_bytes also hides unsure leaks, but not the notes, which are no leaks.
hidden_by_min_bytes(static_crt_hidden "[0-9,]+" "[0-9,]+" "[0-9,]+")
add_min_bytes_test(static_crt_fallback_min_bytes static_crt_fallback
  "crt_blocks=1:min_bytes=1000000"
  "\n==== mlt: [1-9][^\n]* ====\n${static_crt_hidden}mlt : note: [0-9,]+ bytes in [0-9,]+ blocks [(][^\n]*[)][;] ${fallback_note}\n"
  "MLT001")

# A /MT exe with a /MD DLL. The DLL's global frees 48 B after the exit point.
set(plugin_leak "${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- dll_global_exit.cpp[(]9[)] main")
set(exe_leak "${location}dll_global_exit.cpp[(]10[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    dll_global_exit.cpp[(]10[)] main")
add_mlt_scenario(static_crt_exe_shared_dll SOURCES dll_global_exit.cpp LIBRARIES global_plugin
  STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${plugin_leak}${exe_leak}\n(${crt_line})?Summary: [^\n]* allocations\n$")
# The other way round; mlt.dll starts first, so the DLL detaches before the report, without the 48 B.
add_library(static_crt_plugin SHARED global_plugin.cpp)
target_link_libraries(static_crt_plugin PRIVATE mlt_compile_options)
keep_pdb(static_crt_plugin)
use_static_crt(static_crt_plugin)
string(REPLACE "dll_global_exit.cpp[(]9[)]" "static_dll_exit.cpp[(]12[)]" late_plugin_leak "${plugin_leak}")
string(REPLACE "dll_global_exit.cpp[(]10[)]" "static_dll_exit.cpp[(]13[)]" late_exe_leak "${exe_leak}")
set(two_leaks "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${late_plugin_leak}${late_exe_leak}\n")
add_mlt_scenario(shared_crt_exe_static_dll SOURCES static_dll_exit.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n${two_leaks}(${crt_line})?Summary: [^\n]* allocations\n$")
add_mlt_scenario(static_crt_exe_static_dll SOURCES static_dll_exit.cpp STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n${two_leaks}(${crt_line})?Summary: [^\n]* allocations\n$")

# The library that is linked first starts first.
target_link_libraries(scenario_shared_crt_exe_static_dll PRIVATE static_crt_plugin)
target_link_libraries(scenario_static_crt_exe_static_dll PRIVATE static_crt_plugin)
# A /MD DLL that starts last finishes first; the report still waits for the /MT one.
add_mlt_scenario(static_dll_after_shared_dll SOURCES static_dll_exit.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 3 modules\n${two_leaks}(${crt_line})?Summary: [^\n]* allocations\n$")
target_link_libraries(scenario_static_dll_after_shared_dll PRIVATE static_crt_plugin heap_owner_plugin)
target_link_options(scenario_static_dll_after_shared_dll PRIVATE /INCLUDE:__imp_owner_alloc)
# A DLL that starts first detaches last. mlt waits for a /MD one, but a /MT one gives no sign when its
# destructors have run, so its 48 B are listed.
function(starts_first_notice out module)
  set(${out} "[[]mlt[]] [A-Za-z]:[^\n]*[\\/]${module} starts before mlt.dll, so blocks that it frees after the exit report may be listed\n" PARENT_SCOPE)
endfunction()
starts_first_notice(first_notice static_crt_plugin.dll)
set(false_leak "${location}global_plugin.cpp[(]17[)]: warning MLT001: 48 bytes in 1 blocks [^\n]*\n[^\n]*")
add_mlt_scenario(static_dll_starts_first SOURCES dll_global_exit.cpp LIBRARIES static_crt_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n${first_notice}==== mlt: 3 leak groups, 3 blocks, 112 bytes ====${false_leak}${plugin_leak}${exe_leak}\n(${crt_line})?Summary: [^\n]* allocations\n$")
add_mlt_scenario(static_dll_starts_first_static_crt SOURCES dll_global_exit.cpp
  LIBRARIES static_crt_plugin STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n${first_notice}==== mlt: 3 leak groups, 3 blocks, 112 bytes ====${false_leak}${plugin_leak}${exe_leak}\n(${crt_line})?Summary: [^\n]* allocations\n$")
set_tests_properties(component.static_dll_starts_first_static_crt PROPERTIES TIMEOUT 60)
# Another /MT DLL, without a PDB; the option makes an exe import it without calling it.
add_library(static_crt_leak_plugin SHARED static_crt_leak_plugin.cpp)
target_link_libraries(static_crt_leak_plugin PRIVATE mlt_compile_options)
target_link_options(static_crt_leak_plugin INTERFACE /INCLUDE:__imp_static_crt_leak)
target_link_options(static_crt_leak_plugin PRIVATE /DEBUG:NONE)
use_static_crt(static_crt_leak_plugin)
starts_first_notice(leak_plugin_notice static_crt_leak_plugin.dll)
add_mlt_scenario(two_static_crt_dlls SOURCES dll_global_exit.cpp
  LIBRARIES static_crt_plugin static_crt_leak_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 3 modules\n(${first_notice}${leak_plugin_notice}|${leak_plugin_notice}${first_notice})==== mlt: 3 leak groups, 3 blocks, 112 bytes ====\n.*Summary: [^\n]* allocations\n$")

# Every leak of a /MT program is listed; the marks in the sources say how sure the report must be.
function(add_owners_test name source pdb_mode)
  cmake_parse_arguments(PARSE_ARGV 3 owners "GL" "" "LINK_OPTIONS")
  set(target scenario_static_crt_${name})
  add_executable(${target} ${source})
  target_link_libraries(${target} PRIVATE mlt::mlt mlt_compile_options)
  keep_pdb(${target})
  use_static_crt(${target})
  target_link_options(${target} PRIVATE ${owners_LINK_OPTIONS})
  if(owners_GL)
    target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/GL>)
    target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/LTCG>)
  endif()
  add_test(NAME component.static_crt_${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}>
            -Dsource=${CMAKE_CURRENT_SOURCE_DIR}/${source}
            -Dmode=$<IF:${is_debug},debug_heap,release_heap>_${pdb_mode}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/check_owners.cmake)
  set_tests_properties(component.static_crt_${name} PROPERTIES TIMEOUT 60
    ENVIRONMENT "MLT_OPTIONS=max_groups=0"
    PASS_REGULAR_EXPRESSION "OWNERS OK" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
endfunction()
foreach(kind empty rich owners)
  add_owners_test(${kind} static_crt_${kind}.cpp pdb)
  add_owners_test(${kind}_gl static_crt_${kind}.cpp pdb GL)
  add_owners_test(${kind}_no_pdb static_crt_${kind}.cpp no_pdb LINK_OPTIONS /DEBUG:NONE)
endforeach()
# The PDB there was made for another exe.
add_owners_test(owners_wrong_pdb static_crt_owners.cpp no_pdb
  LINK_OPTIONS /PDBALTPATH:$<TARGET_PDB_FILE:scenario_static_crt_empty>)
unsure_warning(warning scenario_static_crt_owners_no_pdb.exe "has no matching PDB")
by_config(warning "" "${warning}")
add_exe_test(NAME component.static_crt_no_pdb_warning COMMAND scenario_static_crt_owners_no_pdb)
set_tests_properties(component.static_crt_no_pdb_warning PROPERTIES
  PASS_REGULAR_EXPRESSION "active: [^\n]*\n${warning}==== mlt: "
  FAIL_REGULAR_EXPRESSION "incomplete;MLT005;$<IF:${is_debug},MLT007,MLT007.*MLT007>")

# free passes the start of the debug heap's block, so mlt misses that it releases one from mlt::new.
by_config(pairs_report
  "1 leak groups, 1 blocks, 4 bytes ====${location}static_crt_pairs.cpp[(]17[)]: "
  "0 leak groups, 0 blocks, 0 bytes ====\n")
add_mlt_scenario(static_crt_pairs SOURCES static_crt_pairs.cpp LIBRARIES mlt::new STATIC_CRT
  PASS_REGEX "==== mlt: ${pairs_report}.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]")

# The debug heap's flags change how it marks blocks: a leak must not pass for one of the CRT, nor a
# freed block that the CRT keeps for a leak.
add_executable(scenario_static_crt_debug_flags static_crt_debug_flags.cpp)
target_link_libraries(scenario_static_crt_debug_flags PRIVATE mlt::mlt mlt_compile_options)
use_static_crt(scenario_static_crt_debug_flags)
keep_pdb(scenario_static_crt_debug_flags)
set(flags_report_untracked "1 leak groups, 1 blocks, 100 bytes ====${location}static_crt_debug_flags.cpp[(]20[)]: ")
set(flags_report_delayed_free "0 leak groups, 0 blocks, 0 bytes ====\n")
foreach(flags untracked delayed_free)
  add_exe_test(NAME component.static_crt_${flags} COMMAND scenario_static_crt_debug_flags ${flags}
    CONFIGURATIONS Debug)
  set_tests_properties(component.static_crt_${flags} PROPERTIES
    PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*==== mlt: ${flags_report_${flags}}"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9]")
endforeach()

# Under ACG the DLL's import table cannot be patched, so its leaks are missing.
add_library(static_unload_plugin SHARED unload_plugin.cpp)
target_link_libraries(static_unload_plugin PRIVATE mlt_compile_options)
use_static_crt(static_unload_plugin)
add_executable(scenario_static_crt_acg acg_skip.cpp)
target_compile_definitions(scenario_static_crt_acg PRIVATE PLUGIN_NAME=L"static_unload_plugin.dll")
target_link_libraries(scenario_static_crt_acg PRIVATE mlt_compile_options)
target_include_directories(scenario_static_crt_acg PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_dependencies(scenario_static_crt_acg mlt static_unload_plugin)
add_exe_test(NAME component.static_crt_acg COMMAND scenario_static_crt_acg)
set_tests_properties(component.static_crt_acg PROPERTIES
  PASS_REGULAR_EXPRESSION "[[]mlt[]] could not hook [^\n]*static_unload_plugin[.]dll\n.*mlt : warning MLT005: [A-Za-z]:[^\n]*[\\/]static_unload_plugin.dll appears to link the C runtime statically [(]/MT or /MTd[)] and could not be hooked[;] its leaks are missing, so this report is incomplete\n==== mlt: [^\n]* bytes [(]incomplete[)] ====\n.*Summary: [^\n]*[;] incomplete: 1 modules not tracked\n$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT007")
# The code for missing leaks and the one for missing symbols come apart, so either can be turned off.
# A /MD plugin has neither, but the header still says that the report lacks its leaks.
set(unload_plugin_warning "")
set(static_unload_plugin_warning "mlt : warning MLT005: [A-Za-z]:[^\n]*[\\/]static_unload_plugin.dll [^\n]* and could not be hooked[;] [^\n]*\n")
foreach(plugin unload_plugin static_unload_plugin)
  set(target scenario_static_exe_acg_${plugin})
  add_executable(${target} acg_skip.cpp)
  target_compile_definitions(${target} PRIVATE PLUGIN_NAME=L"${plugin}.dll" EXE_LEAK)
  target_link_libraries(${target} PRIVATE mlt_compile_options)
  target_include_directories(${target} PRIVATE ${PROJECT_SOURCE_DIR}/src)
  use_static_crt(${target})
  add_dependencies(${target} mlt ${plugin})
  unsure_warning(warning ${target}.exe "this report has no symbols")
  by_config(warning "" "${warning}")
  add_exe_test(NAME component.static_exe_acg_${plugin} COMMAND ${target})
  set_tests_properties(component.static_exe_acg_${plugin} PROPERTIES
    PASS_REGULAR_EXPRESSION "${mismatch_notice}${warning}${${plugin}_warning}==== mlt: [^\n]* bytes [(]incomplete[)] ====\n(.*\n)?mlt : warning MLT001: 24 bytes in 1 blocks "
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT005.*MLT005;MLT007.*MLT007")
endforeach()
# A packed module hides its imports, so mlt neither hooks it nor names it.
add_executable(scenario_hidden_imports hidden_imports.cpp)
target_link_libraries(scenario_hidden_imports PRIVATE mlt_compile_options)
add_dependencies(scenario_hidden_imports mlt static_crt_leak_plugin)
add_exe_test(NAME component.static_crt_hidden_imports COMMAND scenario_hidden_imports)
set_tests_properties(component.static_crt_hidden_imports PROPERTIES
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\n"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[57];incomplete")
# Only the debug CRT prints the snapshot for a stuck thread; see stuck_thread_exit.
add_mlt_scenario(static_crt_snapshot SOURCES stuck_thread_exit.cpp
  LIBRARIES global_plugin static_crt_leak_plugin mlt_iat_patch CONFIGURATIONS Debug
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] a thread is still inside a CRT call after 1 second[;] printing a snapshot [^\n]*\n[[]mlt[]] active: [^\n]*\n${leak_plugin_notice}==== mlt: [^\n]* bytes ====\n.*Summary: [^\n]*\n$")
target_include_directories(scenario_static_crt_snapshot PRIVATE ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(component.static_crt_snapshot PROPERTIES TIMEOUT 30)

add_mlt_scenario(static_crt_new_layer SOURCES global_ctor_leak.cpp LIBRARIES mlt::new STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 1 modules\n==== mlt: 1 leak groups, 1 blocks, 72 bytes ====${location}global_ctor_leak.cpp[(](6|9)[)]: warning MLT001: 72 bytes [^\n]*\n[^\n]*\n${crt_line}Summary: [^\n]* allocations\n$")

# Blocks from a /MD DLL are released in a /MT module, a DLL first and then the exe itself.
# The /MT module's own HeapAlloc block is listed, those of its CRT are not.
add_library(heap_owner_plugin SHARED heap_owner_plugin.cpp)
target_link_libraries(heap_owner_plugin PRIVATE mlt_compile_options)
keep_pdb(heap_owner_plugin)
add_library(static_crt_release_plugin SHARED static_crt_release.cpp)
target_link_libraries(static_crt_release_plugin PRIVATE mlt_compile_options)
keep_pdb(static_crt_release_plugin)
use_static_crt(static_crt_release_plugin)
set(resized_leak "==== mlt: 2 leak groups, 2 blocks, 300,040 bytes ====${location}static_crt_release.cpp[(]11[)]: warning MLT001: 300,000 bytes in 1 blocks [^\n]*\n[^\n]*${location}static_crt_release.cpp[(]7[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*\n(${crt_line})?Summary: [^\n]* allocations\nSCENARIO OK\n")
starts_first_notice(release_plugin_notice static_crt_release_plugin.dll)
add_mlt_scenario(static_crt_dll_release SOURCES static_crt_release_main.cpp
  LIBRARIES static_crt_release_plugin heap_owner_plugin
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 3 modules\n${release_plugin_notice}${resized_leak}")
add_mlt_scenario(static_crt_exe_release SOURCES static_crt_release_main.cpp static_crt_release.cpp
  LIBRARIES heap_owner_plugin STATIC_CRT
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 2 modules\n${resized_leak}")

# None of these DLLs has a static CRT, and neither has kernel32, which has the same imports.
add_library(resource_only SHARED resource_only.rc)
set_target_properties(resource_only PROPERTIES LINKER_LANGUAGE CXX)
target_link_options(resource_only PRIVATE /NOENTRY)
add_subdirectory(no_crt)
add_executable(scenario_shared_crt_kinds shared_crt_kinds.cpp)
target_link_libraries(scenario_shared_crt_kinds PRIVATE mlt_compile_options)
add_dependencies(scenario_shared_crt_kinds mlt resource_only no_crt_plugin indirect_crt_plugin
  own_startup_plugin)
file(TO_CMAKE_PATH "$ENV{SystemRoot}/System32/ucrtbase.dll" system_crt)
add_custom_command(TARGET scenario_shared_crt_kinds POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${system_crt}"
          $<TARGET_FILE_DIR:scenario_shared_crt_kinds>/app_local_crt.dll)
foreach(hook_system_modules 0 1)
  set(test_name component.shared_crt_kinds_system_${hook_system_modules})
  add_exe_test(NAME ${test_name} COMMAND scenario_shared_crt_kinds)
  set_tests_properties(${test_name} PROPERTIES
    ENVIRONMENT "MLT_OPTIONS=hook_system_modules=${hook_system_modules}"
    PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*==== mlt: [^\n]* bytes ====\n(.*\n)?Summary: [^\n]* allocations\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[57];incomplete;could not hook")
endforeach()

# What reaches a debugger, with stderr thrown away as in a GUI program.
add_executable(debugger_output debugger_output.cpp)
target_link_libraries(debugger_output PRIVATE mlt_compile_options)
function(add_debugger_test name target options pass_regex)
  add_exe_test(NAME component.${name} COMMAND debugger_output $<TARGET_FILE:${target}>)
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 60
    ENVIRONMENT "MLT_OPTIONS=${options}"
    PASS_REGULAR_EXPRESSION "${pass_regex}"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;${ARGN}")
endfunction()
add_debugger_test(static_crt_debugger scenario_static_crt_leak "report=text"
  "${static_crt_leak_report}.*program exited with 0\n")
add_debugger_test(static_crt_msbuild_debugger scenario_static_crt_leak "report=msbuild"
  "${static_crt_leak_lines}.*program exited with 0\n" "====")
add_debugger_test(shared_crt_debugger scenario_single_leak "report=text"
  "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====\n.*program exited with 0\n" "MLT00[57]" incomplete)
add_debugger_test(not_hooked_debugger scenario_acg_skip "debugger_output=1"
  "[[]mlt[]] could not hook [A-Za-z]:[^\n]*[\\/]unload_plugin[.]dll\n.*program exited with 0\n"
  "could not hook.*could not hook")
add_debugger_test(not_hooked_debugger_off scenario_acg_skip "debugger_output=0"
  "program exited with 0\n" "[[]mlt[]]")

# Another program owns the mutex of OutputDebugString, or listens as DebugView does.
# They run alone, because they affect every program that writes debug output.
add_executable(debug_output_peer debug_output_peer.cpp)
target_link_libraries(debug_output_peer PRIVATE mlt_compile_options)
function(add_debug_peer_test name mode)
  # Not add_exe_test, which would hide the code for a skip. Without a regex CTest checks the code.
  add_test(NAME component.debug_output_${name} COMMAND debug_output_peer ${mode} ${ARGN})
  set_tests_properties(component.debug_output_${name} PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE
    SKIP_RETURN_CODE 77
    ENVIRONMENT "MLT_OPTIONS=debugger_output=1")
endfunction()
foreach(crt md mt)
  set(target scenario_debug_lines_exit_${crt})
  add_executable(${target} debug_lines_exit.cpp)
  target_link_libraries(${target} PRIVATE mlt::mlt mlt_compile_options)
  keep_pdb(${target})
  if(crt STREQUAL mt)
    use_static_crt(${target})
  endif()
  foreach(mode held held_with_listener listener slow_listener strict_listener deaf_listener abandoned)
    add_debug_peer_test(${mode}_${crt} ${mode} $<TARGET_FILE:${target}>)
  endforeach()
  # A thread of the program itself owns the mutex.
  add_debug_peer_test(held_by_own_thread_${crt} quiet $<TARGET_FILE:${target}> own_thread)
  # With a debugger attached, the mutex does not matter.
  add_debug_peer_test(held_debugger_${crt} held
    $<TARGET_FILE:debugger_output> $<TARGET_FILE:${target}>)
endforeach()
# mlt says that it could not hook a DLL while it owns the loader lock.
add_debug_peer_test(held_not_hooked held_at_start $<TARGET_FILE:scenario_acg_skip>)

# Like add_exe_test, but stdout and stderr keep their order.
function(add_checked_test name target)
  string(REPLACE ";" "$<SEMICOLON>" arguments "${ARGN}")
  add_test(NAME component.${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}>
            "-Dscenario_argument=${arguments}" -Dany_output=1
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 60)
endfunction()
function(add_checked_scenario name)
  cmake_parse_arguments(PARSE_ARGV 1 scenario "" "PASS_REGEX" "SOURCES;LIBRARIES;FAIL_REGEX")
  set(target scenario_${name})
  add_executable(${target} ${scenario_SOURCES})
  target_link_libraries(${target} PRIVATE ${scenario_LIBRARIES} mlt::mlt mlt_compile_options)
  keep_pdb(${target})
  add_checked_test(${name} ${target})
  set(fail_regex "CMake Error" "SCENARIO FAIL" ${scenario_FAIL_REGEX})
  set_tests_properties(component.${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "${scenario_PASS_REGEX}" FAIL_REGULAR_EXPRESSION "${fail_regex}")
endfunction()

# DLLs loaded while the program runs are hooked before any of their code runs.
add_library(late_load_dependency SHARED late_load_dependency.cpp)
add_library(late_load_plugin SHARED late_load_plugin.cpp)
target_link_libraries(late_load_plugin PRIVATE late_load_dependency)
foreach(plugin late_load_dependency late_load_plugin)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  keep_pdb(${plugin})
endforeach()
set(late_load_report "==== mlt: 6 leak groups, 6 blocks, 621 bytes ====${location}late_load_dependency.cpp[(]14[)]: warning MLT001: 106 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_dependency.cpp[(](8|10)[)]: warning MLT001: 105 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]20[)]: warning MLT001: 104 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]19[)]: warning MLT001: 103 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]28[)]: warning MLT001: 102 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(](12|14)[)]: warning MLT001: 101 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
add_checked_scenario(late_load SOURCES late_load.cpp PASS_REGEX "${late_load_report}")
add_dependencies(scenario_late_load late_load_plugin)

# The final report names the source line of each version, though both had one path and address.
foreach(version first second)
  add_library(${version}_version_plugin SHARED replaced_plugin.cpp)
  target_link_libraries(${version}_version_plugin PRIVATE mlt_compile_options)
  target_link_options(${version}_version_plugin PRIVATE /BASE:0x7ff610000000 /DYNAMICBASE:NO)
  keep_pdb(${version}_version_plugin)
endforeach()
target_compile_definitions(second_version_plugin PRIVATE SECOND_VERSION)
add_checked_scenario(replaced_dll SOURCES replaced_dll.cpp PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}replaced_plugin.cpp[(]14[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]14[)] [^\n]*leak_in_first <- [^\n]*\nSummary: .*SCENARIO OK\n.*==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}replaced_plugin.cpp[(]8[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]8[)] [^\n]*leak_in_second <- [^\n]*${location}replaced_plugin.cpp[(]14[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]14[)] [^\n]*leak_in_first <- [^\n]*\nSummary: ")
add_dependencies(scenario_replaced_dll first_version_plugin second_version_plugin)

# The leaks of a DLL never count for another one with the same stacks.
foreach(twin first second)
  add_library(${twin}_twin_plugin SHARED twin_plugin.cpp)
  target_link_libraries(${twin}_twin_plugin PRIVATE mlt_compile_options)
  target_link_options(${twin}_twin_plugin PRIVATE /BASE:0x7ff630000000 /DYNAMICBASE:NO)
  keep_pdb(${twin}_twin_plugin)
endforeach()
set(twin_leak "[A-Za-z]:[^\n]*twin_dlls.cpp[(][0-9]+[)]: warning MLT001: 200 bytes in 5 blocks [(]40 B each[)]\n    ")
add_checked_scenario(twin_dlls SOURCES twin_dlls.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 10 blocks, 400 bytes ====\n${twin_leak}(first_twin_plugin.dll[+]0x[^\n]*\n${twin_leak}second|second_twin_plugin.dll[+]0x[^\n]*\n${twin_leak}first)_twin_plugin.dll[+]0x")
add_dependencies(scenario_twin_dlls first_twin_plugin second_twin_plugin)

# A DLL with one heap import that mlt does not know is skipped whole.
add_library(foreign_free_plugin SHARED foreign_free_plugin.cpp)
target_link_libraries(foreign_free_plugin PRIVATE mlt_compile_options)
add_checked_scenario(foreign_free SOURCES foreign_free.cpp LIBRARIES foreign_free_plugin
  PASS_REGEX "[[]mlt[]] could not hook [^\n]*foreign_free_plugin[.]dll\n[[]mlt[]] active: [^\n]*hooked 1 modules\n[[]mlt[]] MLT003 is partly off: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes [(]incomplete[)] ====\n.*SCENARIO OK"
  FAIL_REGEX "48 bytes" "could not hook.*could not hook")

# The line printed at once names the DLL that made the mistake, not the one that was there before.
set(replaced_error_regex "MLT002[^\n]* at first_version_plugin[.]dll[+]0x[^\n]*\n[[]mlt[]] MLT002[^\n]* at second_version_plugin[.]dll[+]0x[^\n]*\nSCENARIO OK\n.*Summary: [^\n]* 2 errors")
add_checked_scenario(replaced_dll_error SOURCES replaced_dll_error.cpp
  PASS_REGEX "${replaced_error_regex}")
add_dependencies(scenario_replaced_dll_error first_version_plugin second_version_plugin)
add_checked_test(replaced_dll_error_no_stack scenario_replaced_dll_error)
set_tests_properties(component.replaced_dll_error_no_stack PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=stack_depth=0"
  PASS_REGULAR_EXPRESSION "${replaced_error_regex}" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")

# DLLs replace each other while a report reads the first symbol. The exe keeps its source lines, a
# line tells why the plugin has none, and the next report has them all. A report for MSBuild has no
# line below a leak.
set(swap_notice "[[]mlt[]] a DLL was loaded while mlt read symbols, so some frames have no file[(]line[)]\n")
foreach(format text msbuild)
  set(swap_report_${format} "")
  foreach(leak
      "swap_in_report.cpp[(]47[)];42;swap_in_report.cpp[(]47[)] [^\n]*leak_large <- swap_in_report.cpp[(]60[)] main"
      "swap_in_report.cpp[(]62[)];40;second_version_plugin.dll[+]0x[^\n]*"
      "swap_in_report.cpp[(]45[)];32;swap_in_report.cpp[(]45[)] [^\n]*leak_small <- swap_in_report.cpp[(]59[)] main")
    list(GET leak 0 place)
    list(GET leak 1 size)
    list(GET leak 2 stack)
    string(APPEND swap_report_${format} "${location}${place}: warning MLT001: ${size} bytes in 1 blocks [^\n]*")
    if(format STREQUAL text)
      string(APPEND swap_report_${format} "\n    ${stack}")
    endif()
  endforeach()
  string(REPLACE "swap_in_report.cpp[(]62[)]" "replaced_plugin.cpp[(]8[)]" swap_next_${format} "${swap_report_${format}}")
  string(REPLACE "second_version_plugin.dll[+]0x" "replaced_plugin.cpp[(]8[)] [^\n]*leak_in_second <- " swap_next_${format} "${swap_next_${format}}")
  set(swap_reports_${format} "${swap_report_${format}}\n${swap_notice}[^\n]*\n?swapped.*${swap_next_${format}}\n[^\n]*\n?SCENARIO OK")
endforeach()
add_checked_scenario(swap_in_report SOURCES swap_in_report.cpp PASS_REGEX "${swap_reports_text}"
  FAIL_REGEX "swapped.*while mlt read symbols")
add_dependencies(scenario_swap_in_report first_version_plugin second_version_plugin)
add_checked_test(swap_in_report_msbuild scenario_swap_in_report)
set_tests_properties(component.swap_in_report_msbuild PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild" PASS_REGULAR_EXPRESSION "${swap_reports_msbuild}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;swapped.*while mlt read symbols")

# A DLL loads for the first time after DbgHelp listed the modules. A line tells why it has no source
# lines, and the next report has them.
set(load_first "${location}load_in_report.cpp[(]14[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n(    second_version_plugin.dll[+]0x[^\n]*\n)?${swap_notice}")
set(load_next "(.*\n)?loaded.*${location}replaced_plugin.cpp[(]8[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*\n?[^\n]*\n?SCENARIO OK")
add_checked_scenario(load_in_report SOURCES load_in_report.cpp PASS_REGEX "${load_first}${load_next}"
  FAIL_REGEX "\nloaded\n.*while mlt read symbols")
add_dependencies(scenario_load_in_report second_version_plugin)
add_checked_test(load_in_report_msbuild scenario_load_in_report)
set_tests_properties(component.load_in_report_msbuild PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild" PASS_REGULAR_EXPRESSION "${load_first}${load_next}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;\nloaded\n.*while mlt read symbols")

# A block that an exit handler takes in a DLL with a cached frame has its source line too.
add_checked_scenario(swapped_back_exit SOURCES swapped_back_exit.cpp
  PASS_REGEX "SCENARIO OK\n.*==== mlt: 2 leak groups, 2 blocks, 88 bytes ====${location}replaced_plugin.cpp[(]36[)]: warning MLT001: 48 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]36[)] plugin_leak_late <- [^\n]*${location}replaced_plugin.cpp[(]8[)]: warning MLT001: 40 bytes in 1 blocks ")
add_dependencies(scenario_swapped_back_exit first_version_plugin second_version_plugin)

# Threads load and unload DLLs while reports run.
add_checked_scenario(late_load_loop SOURCES late_load_loop.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}late_load_loop.cpp[(][0-9]+[)]: warning MLT001: 32 bytes in 1 blocks ")
add_dependencies(scenario_late_load_loop first_version_plugin second_version_plugin)

# The exit report waits for the destructors of a late DLL, unless it is gone by then.
set(late_global_regex "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_global_exit.cpp[(]31[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: ")
add_checked_scenario(late_global_exit SOURCES late_global_exit.cpp
  PASS_REGEX "${late_global_regex}"
  FAIL_REGEX "48 bytes" "report has no symbols")
add_dependencies(scenario_late_global_exit global_plugin)
add_checked_test(late_global_exit_call scenario_late_global_exit exit)
set_tests_properties(component.late_global_exit_call PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_global_regex}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;48 bytes;report has no symbols")
add_checked_test(late_global_unloaded scenario_late_global_exit unload)
set_tests_properties(component.late_global_unloaded PROPERTIES
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}late_global_exit.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n    global_plugin.dll[+]0x[0-9a-f]+ <- late_global_exit.cpp[(][^\n]*${location}late_global_exit.cpp[(]31[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: "
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;48 bytes;waits for;report has no symbols")

# The destructor of a DLL ends the process, so all there is to print is the report from before.
add_library(ending_plugin SHARED ending_plugin.cpp)
add_library(static_ending_plugin SHARED ending_plugin.cpp)
use_static_crt(static_ending_plugin)
target_link_libraries(ending_plugin PRIVATE mlt_compile_options)
target_link_libraries(static_ending_plugin PRIVATE mlt_compile_options)
keep_pdb(static_ending_plugin)
foreach(kind late late_static start)
  set(target scenario_${kind}_ending)
  add_executable(${target} ending_destructor.cpp)
  target_link_libraries(${target} PRIVATE mlt::mlt mlt_compile_options)
  target_compile_definitions(${target} PRIVATE
    PLUGIN_NAME=L"$<$<STREQUAL:${kind},late_static>:static_>ending_plugin.dll")
  keep_pdb(${target})
  # A DLL from the start detaches after mlt.dll or, as here, before it without a notice.
  set(first_line "provisional exit report")
  if(NOT kind STREQUAL start)
    set(first_line "exit report waits for 1 DLL")
  endif()
  foreach(way exit _exit ExitProcess TerminateProcess crash)
    # Windows keeps the code of the first exit, with or without mlt.
    set(expected_code 0)
    if(way STREQUAL TerminateProcess)
      set(expected_code 7)
    elseif(way STREQUAL crash)
      set(expected_code "Access violation")
    endif()
    set(test component.${kind}_ending_${way})
    add_test(NAME ${test}
      COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}> -Dscenario_argument=${way}
              "-Dexpected_exit_code=${expected_code}" "-Dexit_message=${first_line}"
              -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
    set_tests_properties(${test} PROPERTIES TIMEOUT 60
      PASS_REGULAR_EXPRESSION "\n[[]mlt[]] provisional exit report, [^\n]*[;] the process ends before they have finished\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}ending_destructor.cpp[(]21[)]: warning MLT001: "
      FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;exit report waits.*exit report waits;provisional.*provisional;Summary: .*Summary: ")
  endforeach()
endforeach()
add_dependencies(scenario_late_ending ending_plugin)
add_dependencies(scenario_late_static_ending static_ending_plugin)
target_link_libraries(scenario_start_ending PRIVATE ending_plugin)
target_compile_definitions(scenario_start_ending PRIVATE START_PLUGIN)

# The release CRT comes with a DLL of a debug program here, and the other way round.
add_library(other_crt_plugin SHARED late_load_dependency.cpp)
target_link_libraries(other_crt_plugin PRIVATE mlt_compile_options)
keep_pdb(other_crt_plugin)
set_target_properties(other_crt_plugin PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<NOT:$<CONFIG:Debug>>:Debug>DLL")
# The /MT one has no PDB, so a release report cannot tell its blocks from those of its CRT.
unsure_warning(warning static_crt_leak_plugin.dll "has no matching PDB")
set(late_kinds_leaks "${location}late_load_dependency.cpp[(]14[)]: warning MLT001: 106 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_dependency.cpp[(](8|10)[)]: warning MLT001: 105 bytes in 1 blocks [^\n]*\n[^\n]*")
set(late_kinds_static_leak "${location}late_kinds.cpp[(][0-9]+[)]: warning MLT001: 56 bytes in 1 blocks [(]56 B each[)]")
by_config(late_kinds_report
  "==== mlt: 3 leak groups, 3 blocks, 267 bytes ====${late_kinds_leaks}${late_kinds_static_leak}\n"
  "${warning}==== mlt: [^\n]* bytes ====${late_kinds_leaks}\n(.*\n)?[^\n]*late_kinds.cpp[(][0-9]+[)]: warning MLT001: 56 bytes in 1 blocks [(]56 B each[)][;] may belong to the C runtime\n")
add_checked_scenario(late_kinds SOURCES late_kinds.cpp
  PASS_REGEX "hooked [0-9]+ modules\n${late_kinds_report}.*SCENARIO OK" FAIL_REGEX "incomplete")
add_dependencies(scenario_late_kinds other_crt_plugin static_crt_leak_plugin)

# Functions that the program looks up itself, by name, by ordinal or through the delay-load helper.
add_checked_scenario(looked_up_functions SOURCES looked_up_functions.cpp PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 216 bytes ====${location}looked_up_functions.cpp[(]57[)]: warning MLT001: 73 bytes in 1 blocks [^\n]*\n[^\n]*${location}looked_up_functions.cpp[(]56[)]: warning MLT001: 72 bytes in 1 blocks [^\n]*\n[^\n]*${location}looked_up_functions.cpp[(]55[)]: warning MLT001: 71 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
add_checked_scenario(delay_load_heap SOURCES delay_load_heap.cpp LIBRARIES OneCore_apiset.lib delayimp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 81 bytes ====${location}delay_load_heap.cpp[(]8[)]: warning MLT001: 81 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
target_link_options(scenario_delay_load_heap PRIVATE /DELAYLOAD:api-ms-win-core-heap-l1-1-0.dll)

# One DLL at one address, loaded thousands of times, stays one entry of the module list.
add_checked_scenario(reload_loop SOURCES reload_loop.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n==== mlt: 1 leak groups, 1 blocks, 16 bytes ====${location}reload_loop.cpp[(]35[)]: warning MLT001: 16 bytes in 1 blocks "
  FAIL_REGEX "MLT00[2-9]")
add_dependencies(scenario_reload_loop first_version_plugin)

# The process may end while a thread loads or unloads a DLL.
add_library(held_block_plugin SHARED held_block_plugin.cpp)
target_link_libraries(held_block_plugin PRIVATE mlt_compile_options)
keep_pdb(held_block_plugin)
add_executable(scenario_late_load_exit late_load_exit.cpp)
target_link_libraries(scenario_late_load_exit PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_late_load_exit)
add_dependencies(scenario_late_load_exit held_block_plugin)
add_test(NAME component.late_load_exit
  COMMAND repeat_exit 100 5000 "==== mlt: 1 leak groups, 1 blocks, 32 bytes ===="
          $<TARGET_FILE:scenario_late_load_exit>)
set_tests_properties(component.late_load_exit PROPERTIES TIMEOUT 90
  PASS_REGULAR_EXPRESSION "REPEAT OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9]")

add_executable(scenario_untracked_dll untracked_dll.cpp)
target_link_libraries(scenario_untracked_dll PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_untracked_dll)
# /MT DLLs that load late, with a dependency.
add_library(late_static_dependency SHARED late_load_dependency.cpp)
add_library(late_static_user_plugin SHARED late_load_plugin.cpp)
target_link_libraries(late_static_user_plugin PRIVATE late_static_dependency)
foreach(plugin late_static_dependency late_static_user_plugin)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  keep_pdb(${plugin})
  use_static_crt(${plugin})
endforeach()
add_dependencies(scenario_late_load late_static_user_plugin)
string(REPLACE "\nSummary: " "\n${crt_line}Summary: " late_static_report "${late_load_report}")
add_checked_test(late_static_load scenario_late_load late_static_user_plugin.dll)
set_tests_properties(component.late_static_load PROPERTIES
  PASS_REGULAR_EXPRESSION "hooked 3 modules\n${late_static_report}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;C runtime statically;may belong")

# One takes the address of a /MD DLL, the other way round, or loads thousands of times.
foreach(kind static shared no_pdb)
  add_library(late_${kind}_plugin SHARED late_static_plugin.cpp)
  target_link_libraries(late_${kind}_plugin PRIVATE mlt_compile_options)
  target_link_options(late_${kind}_plugin PRIVATE /BASE:0x7ff620000000 /DYNAMICBASE:NO)
  keep_pdb(late_${kind}_plugin)
endforeach()
target_link_options(late_no_pdb_plugin PRIVATE /DEBUG:NONE)
use_static_crt(late_static_plugin)
add_executable(scenario_late_static_dll late_static_dll.cpp)
target_link_libraries(scenario_late_static_dll PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_late_static_dll)
add_dependencies(scenario_late_static_dll late_static_plugin late_shared_plugin late_no_pdb_plugin
  first_version_plugin second_version_plugin)
function(late_static_leaks out place note)
  set(leaks "")
  foreach(leak ${ARGN})
    string(REGEX REPLACE "=.*" "" line "${leak}")
    string(REGEX REPLACE ".*=" "" size "${leak}")
    string(REPLACE "LINE" "${line}" leak_place "${place}")
    string(APPEND leaks "${location}${leak_place}: warning MLT001: ${size} bytes in 1 blocks [(]${size} B each[)]${note}\n[^\n]*")
  endforeach()
  set(${out} "${leaks}" PARENT_SCOPE)
endfunction()
late_static_leaks(plugin_leaks "late_static_plugin.cpp[(]LINE[)]" "" "20=44" "19=40")
late_static_leaks(both_leaks "late_static_plugin.cpp[(]LINE[)]" "" "20=44" "20=44" "19=40" "19=40")
late_static_leaks(gone_leaks "late_static_(plugin|dll).cpp[(][0-9]+[)]" "" "20=44" "19=40")
late_static_leaks(unsure_gone_leaks "late_static_(plugin|dll).cpp[(][0-9]+[)]" "[;] may belong to the C runtime" "20=44" "19=40")
set(two_late_leaks "==== mlt: 2 leak groups, 2 blocks, 84 bytes ====")
set(four_late_leaks "==== mlt: 4 leak groups, 4 blocks, 168 bytes ====")
# The code of a release DLL that is gone can no longer tell whose its blocks are. Exactly the two
# leaks are left, so its CRT gave everything back.
set(gone_warning "mlt : warning MLT007: [A-Za-z]:[^\n]*[\\/]late_static_plugin.dll appears to link the C runtime statically [(]/MT or /MTd[)] and was unloaded[;] 2 listed blocks may belong to the C runtime\n")
by_config(late_static_unload_regex
  "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked [12] modules\n${two_late_leaks}${gone_leaks}\nSummary: "
  "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked [12] modules\n${gone_warning}${two_late_leaks}${unsure_gone_leaks}\nSummary: ")
# The exit report waits for a DLL that is still loaded.
set(late_wait_line "[[]mlt[]] exit report waits for 1 DLL[^\n]*\n")
# The first report has read the symbols of the DLL before it goes.
set(late_static_static_first_regex "${two_late_leaks}${plugin_leaks}\n${crt_line}Summary: .*SCENARIO OK\n.*${four_late_leaks}${both_leaks}\nSummary: ")
set(late_static_shared_first_regex "${two_late_leaks}${plugin_leaks}\nSummary: .*SCENARIO OK\n${late_wait_line}[^\n]*, hooked [23] modules\n${four_late_leaks}${both_leaks}\n(${crt_line})?Summary: ")
# Nothing is unsure about a /MD DLL, even without symbols at the address of a /MT one.
set(late_static_no_pdb_second_regex "SCENARIO OK\n${late_wait_line}[^\n]*, hooked [23] modules\n${four_late_leaks}${location}")
set(no_late_leaks "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\nSummary: ")
set(swap_elsewhere_report "${two_late_leaks}${plugin_leaks}\n${crt_line}Summary: [^\n]*\n")
set(late_static_swap_elsewhere_regex "${swap_elsewhere_report}[^\n]*\n${swap_elsewhere_report}SCENARIO OK\n${late_wait_line}[^\n]*\n${two_late_leaks}")
set(late_static_cycle_regex "SCENARIO OK\n[^\n]*, hooked [12] modules\n${no_late_leaks}")
set(late_static_threads_regex "SCENARIO OK\n[^\n]*, hooked [0-9]+ modules\n${no_late_leaks}")
foreach(mode unload static_first shared_first no_pdb_second swap_elsewhere cycle threads)
  add_checked_test(late_static_${mode} scenario_late_static_dll ${mode})
  set_tests_properties(component.late_static_${mode} PROPERTIES
    PASS_REGULAR_EXPRESSION "${late_static_${mode}_regex}"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-4]")
endforeach()
foreach(mode static_first shared_first no_pdb_second swap_elsewhere)
  set_property(TEST component.late_static_${mode} APPEND PROPERTY
    FAIL_REGULAR_EXPRESSION "may belong")
endforeach()

# mlt_watch follows the leaks of a /MT DLL that loads while the program runs, with their lines.
add_executable(scenario_watch_late_static watch_late_static.cpp)
target_link_libraries(scenario_watch_late_static PRIVATE mlt::mlt mlt_compile_options)
add_dependencies(scenario_watch_late_static late_static_plugin)
set(growing_line "[A-Za-z]:[^\n]*[\\/]late_static_plugin.cpp[(]LINE[)]: warning MLT006: still growing: [^\n]*\n[^\n]*\n")
string(REPLACE "LINE" "20" heap_line "${growing_line}")
string(REPLACE "LINE" "19" malloc_line "${growing_line}")
# The debug CRT asks HeapAlloc for more than the 40 bytes, and the larger leak comes first.
by_config(late_static_lines "${malloc_line}${heap_line}" "${heap_line}${malloc_line}")
add_exe_test(NAME component.mlt_watch_late_static
  COMMAND mlt_watch --interval-ms 200 $<TARGET_FILE:scenario_watch_late_static>)
set_tests_properties(component.mlt_watch_late_static PROPERTIES
  PASS_REGULAR_EXPRESSION "[[]mlt watch[]] summary: 2 growing leaks in the last of [0-9]+ scans\n${late_static_lines}[[]mlt watch[]] last totals: "
  FAIL_REGULAR_EXPRESSION "mlt watch[]] error;MLT00[2-5]")

# A /MT DLL that loads while a report reads symbols. The blocks of its CRT are not taken for certain
# leaks then, and the next report tells them apart.
add_library(static_version_plugin SHARED replaced_plugin.cpp)
target_link_libraries(static_version_plugin PRIVATE mlt_compile_options)
keep_pdb(static_version_plugin)
use_static_crt(static_version_plugin)
add_dependencies(scenario_load_in_report static_version_plugin)
set(static_load_leak "warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]")
by_config(static_load_first
  "active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}load_in_report.cpp[(]14[)]: ${static_load_leak}\n"
  "active: [^\n]*\nmlt : warning MLT007: [^\n]*static_version_plugin.dll [^\n]* and was loaded while mlt read symbols[;] [0-9,]+ listed blocks may belong to the C runtime\n==== .*${location}load_in_report.cpp[(]14[)]: ${static_load_leak}[;] may belong to the C runtime\n")
add_checked_test(load_in_report_static scenario_load_in_report static_version_plugin.dll)
set_tests_properties(component.load_in_report_static PROPERTIES
  PASS_REGULAR_EXPRESSION "${static_load_first}.*${swap_notice}.*\nloaded\n[^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}replaced_plugin.cpp[(]14[)]: ${static_load_leak}\n[^\n]*\n${crt_line}Summary: [^\n]*\nSCENARIO OK"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;\nloaded\n.*(MLT00[57]|may belong|while mlt read symbols)")

# The exit report waits for the destructors of a late /MT DLL too, or of one loaded on first use.
add_executable(scenario_late_static_global_exit late_global_exit.cpp)
target_compile_definitions(scenario_late_static_global_exit PRIVATE
  PLUGIN_NAME=L"static_crt_plugin.dll")
target_link_libraries(scenario_late_static_global_exit PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_late_static_global_exit)
add_dependencies(scenario_late_static_global_exit static_crt_plugin)
string(REPLACE "\nSummary: " "\n(${crt_line})?Summary: " late_static_global_regex "${late_global_regex}")
foreach(mode return exit)
  add_checked_test(late_static_global_${mode} scenario_late_static_global_exit ${mode})
  set_tests_properties(component.late_static_global_${mode} PROPERTIES
    PASS_REGULAR_EXPRESSION "${late_static_global_regex}"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;48 bytes;report has no symbols;may belong")
endforeach()
add_checked_scenario(delay_load_static_dll SOURCES static_dll_exit.cpp
  LIBRARIES static_crt_plugin delayimp
  PASS_REGEX "SCENARIO OK\n${late_wait_line}[[]mlt[]] active: [^\n]*, hooked 2 modules\n${two_leaks}(${crt_line})?Summary: [^\n]* allocations\n+$")
target_link_options(scenario_delay_load_static_dll PRIVATE /DELAYLOAD:static_crt_plugin.dll)

# Each side frees blocks that the other one took from the process heap.
add_library(late_static_frees_plugin SHARED untracked_plugin.cpp)
target_link_libraries(late_static_frees_plugin PRIVATE mlt_compile_options)
keep_pdb(late_static_frees_plugin)
use_static_crt(late_static_frees_plugin)
add_checked_test(late_static_frees scenario_untracked_dll
  $<TARGET_FILE:late_static_frees_plugin> static)
# The same with functions that the plugin gets from GetProcAddress.
add_checked_test(late_static_looked_up scenario_untracked_dll
  $<TARGET_FILE:late_static_frees_plugin> looked_up)
# A release plugin ends in a jump to HeapAlloc, so it is not in the stack. Windows may give each of
# its four loads another address.
set(frees_report "[[]mlt[]] active: [^\n]*, hooked [2-5] modules\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}untracked_($<IF:$<CONFIG:Release>,dll,plugin>).cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n[^\n]*${location}untracked_dll.cpp[(]105[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\n(${crt_line})?Summary: [^\n]* allocations\n")
set_tests_properties(component.late_static_frees component.late_static_looked_up PROPERTIES
  PASS_REGULAR_EXPRESSION "^${frees_report}SCENARIO OK\n${late_wait_line}${frees_report}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-4]")

# A /MT exe, whose CRT is gone before the late DLL runs its destructors.
add_executable(scenario_late_static_both_exit late_global_exit.cpp)
target_compile_definitions(scenario_late_static_both_exit PRIVATE
  PLUGIN_NAME=L"static_crt_plugin.dll")
target_link_libraries(scenario_late_static_both_exit PRIVATE mlt::mlt mlt_compile_options)
use_static_crt(scenario_late_static_both_exit)
keep_pdb(scenario_late_static_both_exit)
add_dependencies(scenario_late_static_both_exit static_crt_plugin)
add_test(NAME component.late_static_both_exit
  COMMAND repeat_exit 100 5000 "==== mlt: 2 leak groups, 2 blocks, 64 bytes ===="
          $<TARGET_FILE:scenario_late_static_both_exit>)
set_tests_properties(component.late_static_both_exit PROPERTIES TIMEOUT 90
  PASS_REGULAR_EXPRESSION "REPEAT OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9]")

# mlt tracks no late DLL once the module list is full, but it must not blame the blocks of one on the
# program either. This mlt.dll takes no late module at all.
add_library(untracked_shared_plugin SHARED untracked_plugin.cpp)
target_link_libraries(untracked_shared_plugin PRIVATE mlt_compile_options)
add_test_mlt(full_list MLT_MODULE_LIMIT=1)
add_executable(scenario_full_list untracked_dll.cpp)
target_link_libraries(scenario_full_list PRIVATE mlt::mlt mlt_compile_options)
set_target_properties(scenario_full_list PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${full_list_dir})
keep_pdb(scenario_full_list)
add_dependencies(scenario_full_list mlt_full_list)
add_checked_test(full_list scenario_full_list $<TARGET_FILE:untracked_shared_plugin> shared)
add_checked_test(full_list_static scenario_full_list $<TARGET_FILE:late_static_frees_plugin> static)
set(untracked_report "[[]mlt[]] active: [^\n]*\n[[]mlt[]] MLT003 is partly off: [^\n]*\n[[]mlt[]] not tracked: [4-9] DLL load[(]s[)] at run time, because mlt already lists [0-9]+ modules, and the limit is 1\n==== mlt: 1 leak groups, 1 blocks, 24 bytes [(]incomplete[)] ====${location}untracked_dll.cpp[(]105[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]* allocations\n")
set_tests_properties(component.full_list component.full_list_static PROPERTIES
  PASS_REGULAR_EXPRESSION "^${untracked_report}SCENARIO OK\n${untracked_report}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[24];error MLT003")

# The report waits for the early loader only, not for the plugin that is gone.
add_library(silent_unload_plugin SHARED silent_unload_plugin.cpp)
target_link_libraries(silent_unload_plugin PRIVATE mlt_compile_options)
target_link_options(silent_unload_plugin PRIVATE /ENTRY:start_without_end)
add_library(early_loader SHARED early_loader.cpp)
target_link_libraries(early_loader PRIVATE mlt_compile_options)
add_dependencies(early_loader silent_unload_plugin)
# Without notices of loads and unloads, mlt asks the loader whether a DLL is still there.
add_test_mlt(no_dll_notices MLT_DLL_NOTICE_FUNCTION="none")
set(no_dll_notices_notice "[[]mlt[]] MLT003 is partly off: [^\n]*\n")
set(no_dll_notices_mark "[(]incomplete[)] ")
foreach(name unseen_unload no_dll_notices)
  add_executable(scenario_${name} unseen_unload.cpp)
  # In this order, so the early loader starts before mlt.dll.
  target_link_libraries(scenario_${name} PRIVATE early_loader mlt::mlt mlt_compile_options)
  keep_pdb(scenario_${name})
  add_checked_test(${name} scenario_${name} $<TARGET_FILE:held_block_plugin>)
  set_tests_properties(component.${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*\n${${name}_notice}==== mlt: 1 leak groups, 1 blocks, 32 bytes ${${name}_mark}====${location}unseen_unload.cpp[(]12[)]: warning MLT001: 32 bytes in 1 blocks "
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
  add_dependencies(scenario_${name} held_block_plugin)
endforeach()
set_target_properties(scenario_no_dll_notices PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${no_dll_notices_dir})
add_dependencies(scenario_no_dll_notices mlt_no_dll_notices)
add_custom_command(TARGET scenario_no_dll_notices POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:early_loader>
          $<TARGET_FILE:silent_unload_plugin> ${no_dll_notices_dir})

# mlt_watch must not give the leak of a DLL to the one that took its address.
add_executable(scenario_watch_replaced_dll watch_replaced_dll.cpp)
target_link_libraries(scenario_watch_replaced_dll PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_watch_replaced_dll)
add_dependencies(scenario_watch_replaced_dll first_version_plugin second_version_plugin)
add_test(NAME component.watch_replaced_dll
  COMMAND watch_host replaced_dll $<TARGET_FILE:scenario_watch_replaced_dll>)
# The host checks the exit code of the program.
set_tests_properties(component.watch_replaced_dll PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*HOST OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;HOST FAIL")

# Once two layer versions are seen, only pairs of new and delete are certain among plain blocks.
add_mlt_scenario(mixed_layers SOURCES mixed_layers.cpp LIBRARIES mlt::new
  PASS_REGEX "${clean_header}\n[^\n]*mixed_layers.cpp[(][0-9]+[)]: error MLT003: mismatched free of ${address} [(]4 B from new at mixed_layers.cpp[(][0-9]+[)], freed with delete${array}[)]\n[^\n]*\nSummary: [^\n]* 1 errors\nSCENARIO OK")
target_include_directories(scenario_mixed_layers PRIVATE ${PROJECT_SOURCE_DIR}/src)

# A DLL without hooks frees tracked blocks and reuses their addresses; only certain errors are left.
# The leak is the false one the README warns about: the array whose address goes to no other start.
add_library(late_plugin SHARED late_plugin.cpp)
target_link_libraries(late_plugin PRIVATE mlt_compile_options)
keep_pdb(late_plugin)
set(certain_errors "active: [^\n]*\n${mismatch_notice}==== mlt: 1 leak groups, 1 blocks, 96 bytes [(]incomplete[)] ====\n.*error MLT003: mismatched free of ${address} [(]20 B from new${array}[^\n]*, freed with delete[)]\n.*error MLT003: mismatched free of ${address} [(]48 B from _aligned_malloc[^\n]*, freed with free[)]\n.*error MLT002: double free of .*error MLT004: invalid free of [^\n]*\n[^\n]*\nSummary: [^\n]* 4 errors\nSCENARIO OK")
# With hooks in the DLL every free is seen, so the leaks are the five of the DLL itself and the last
# mismatch is certain too.
set(late_dll_header "hooked 2 modules\n==== mlt: 5 leak groups, 5 blocks, 280 bytes ====")
set(late_dll_leaks "")
set(late_dll_unloaded_leaks "")
foreach(line 116 118 120 122 127)
  set(late_dll_callers " <- late_dll.cpp[(]64[)][^\n]* <- late_dll.cpp[(]${line}[)] main")
  string(APPEND late_dll_leaks "${location}late_plugin.cpp[(]34[)]: warning MLT001: 56 bytes in 1 blocks [^\n]*\n    late_plugin.cpp[(]34[)] late_leak${late_dll_callers}")
  string(APPEND late_dll_unloaded_leaks "${location}late_dll.cpp[(]64[)]: warning MLT001: 56 bytes in 1 blocks [^\n]*\n    late_plugin.dll[+]0x[0-9a-f]+${late_dll_callers}")
endforeach()
set(late_dll_errors "${location}late_dll.cpp[(]133[)]: error MLT003: mismatched free of ${address} [(]20 B from new${array} at late_dll.cpp[(]132[)], freed with delete[)]\n[^\n]*${location}late_dll.cpp[(]136[)]: error MLT003: mismatched free of ${address} [(]48 B from _aligned_malloc at late_dll.cpp[(]125[)], freed with free[)]\n[^\n]*${location}late_dll.cpp[(]139[)]: error MLT002: double free of ${address} [(]48 B, allocated at late_dll.cpp[(]137[)][)]\n[^\n]*${location}late_dll.cpp[(]142[)]: error MLT004: invalid free of [^\n]*\n[^\n]*${location}late_dll.cpp[(]144[)]: error MLT003: mismatched free of ${address} [(]52 B from new at late_dll.cpp[(]143[)], freed with free[)]\n[^\n]*\nSummary: [^\n]* 5 errors\nSCENARIO OK")
add_mlt_scenario(late_dll SOURCES late_dll.cpp LIBRARIES mlt_iat_patch mlt::new
  PASS_REGEX "${late_dll_header}${late_dll_leaks}${late_dll_errors}")
target_include_directories(scenario_late_dll PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_dependencies(scenario_late_dll late_plugin)
# A reload counts as one more module when Windows gives the DLL another address.
string(REPLACE "hooked 2" "hooked [23]" late_dll_unloaded_header "${late_dll_header}")
add_exe_test(NAME component.late_dll_unloaded COMMAND scenario_late_dll unload)
set_tests_properties(component.late_dll_unloaded PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_dll_unloaded_header}${late_dll_unloaded_leaks}${late_dll_errors}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_exe_test(NAME component.unhooked_dll COMMAND scenario_late_dll unhooked)
add_exe_test(NAME component.unhooked_dll_unloaded COMMAND scenario_late_dll unhooked unload)
# Without stacks the DLL must still be noticed.
add_exe_test(NAME component.unhooked_dll_no_stack COMMAND scenario_late_dll unhooked)
set_tests_properties(component.unhooked_dll_no_stack PROPERTIES ENVIRONMENT "MLT_OPTIONS=stack_depth=0")
set_tests_properties(component.unhooked_dll component.unhooked_dll_unloaded
  component.unhooked_dll_no_stack PROPERTIES
  PASS_REGULAR_EXPRESSION "${certain_errors}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# The notice is not a diagnostic, but msbuild reports need it as well.
add_exe_test(NAME component.unhooked_dll_msbuild COMMAND scenario_late_dll unhooked)
set_tests_properties(component.unhooked_dll_msbuild PROPERTIES ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGULAR_EXPRESSION "\n${mismatch_notice}[A-Za-z]:[^\n]*: warning MLT001: .*SCENARIO OK\n${mismatch_notice}[A-Za-z]:"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;====")
# The snapshot of a debug build and the late report of a release build carry the notice too.
add_exe_test(NAME component.stuck_late_dll COMMAND scenario_stuck_thread_exit late_dll)
add_dependencies(scenario_stuck_thread_exit late_plugin)
target_include_directories(scenario_stuck_thread_exit PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(scenario_stuck_thread_exit PRIVATE mlt_iat_patch)
set_tests_properties(component.stuck_late_dll PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] $<IF:${is_debug},a thread is still inside a CRT call after 1 second[;] printing a snapshot,exit report waits for 1 DLL>[^\n]*\n[[]mlt[]] active: [^\n]*\n${mismatch_notice}==== mlt: 0 leak groups, 0 blocks, 0 bytes [(]incomplete[)] ===="
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# A hooked DLL and a Windows DLL loaded late must not silence any mismatch.
set(dll_mismatch_regex "hooked 2 modules\n${clean_header}")
expect_error(dll_mismatch_regex dll_mismatch.cpp 14
  "MLT003: mismatched free of ${address} [(]4 B from new at dll_mismatch.cpp[(]13[)], freed with free[)]")
expect_error(dll_mismatch_regex dll_mismatch.cpp 16
  "MLT003: mismatched free of ${address} [(]24 B from malloc at dll_mismatch.cpp[(]15[)], freed with delete[)]")
expect_error(dll_mismatch_regex dll_mismatch.cpp 18
  "MLT003: mismatched free of ${address} [(]4 B from new at dll_mismatch.cpp[(]17[)], freed with delete${array}[)]")
add_mlt_scenario(dll_mismatch SOURCES dll_mismatch.cpp LIBRARIES boundary_plugin mlt::new
  PASS_REGEX "${dll_mismatch_regex}\nSummary: [^\n]* 3 errors\nSCENARIO OK")
# Only the block whose nested realloc failed is still alive.
add_mlt_scenario(reserve_handler SOURCES reserve_handler.cpp LIBRARIES mlt::new
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 77 bytes ====\n.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]")

# Win32 heap functions, on the process heap and on private ones.
add_mlt_scenario(heap_alloc_leak SOURCES heap_alloc_leak.cpp
  PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 120 bytes ====${location}heap_alloc_leak.cpp[(]12[)]: warning MLT001: 56 bytes in 1 blocks [(]56 B each[)]\n    heap_alloc_leak.cpp[(]12[)] main${location}heap_alloc_leak.cpp[(]11[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    heap_alloc_leak.cpp[(]11[)] main${location}heap_alloc_leak.cpp[(]10[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    heap_alloc_leak.cpp[(]10[)] main\nSummary: [^\n]* 6 allocations\n.*SCENARIO OK")
# The same through api-ms-win-core-heap-l1-1-0, whose HeapFree and HeapDestroy have other addresses.
add_mlt_scenario(heap_api_set_leak SOURCES heap_alloc_leak.cpp LIBRARIES OneCore_apiset.lib
  PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 120 bytes ====${location}heap_alloc_leak.cpp[(]12[)]: .*Summary: [^\n]* 6 allocations\n.*SCENARIO OK")
# Resized blocks are listed where HeapReAlloc was called, a block it could not grow where it came from.
add_mlt_scenario(heap_realloc SOURCES heap_realloc.cpp
  PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 200,128 bytes ====${location}heap_realloc.cpp[(]11[)]: warning MLT001: 200,000 bytes in 1 blocks [^\n]*\n[^\n]*${location}heap_realloc.cpp[(]15[)]: warning MLT001: 80 bytes in 1 blocks [^\n]*\n[^\n]*${location}heap_realloc.cpp[(]18[)]: warning MLT001: 48 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: .*SCENARIO OK")
set(heap_destroy_regex "==== mlt: 3 leak groups, 3 blocks, 264 bytes ====${location}heap_destroy.cpp[(]45[)]: warning MLT001: 104 bytes in 1 blocks [^\n]*\n[^\n]*${location}heap_destroy.cpp[(]43[)]: warning MLT001: 88 bytes in 1 blocks [^\n]*\n[^\n]*${location}heap_destroy.cpp[(]35[)]: warning MLT001: 72 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: .*SCENARIO OK")
add_mlt_scenario(heap_destroy SOURCES heap_destroy.cpp PASS_REGEX "${heap_destroy_regex}")
add_mlt_scenario(heap_api_set_destroy SOURCES heap_destroy.cpp LIBRARIES OneCore_apiset.lib
  PASS_REGEX "${heap_destroy_regex}")
# HeapDestroy then runs the hook of kernelbase inside the hook of the exe.
add_exe_test(NAME component.heap_destroy_system COMMAND scenario_heap_destroy)
set_tests_properties(component.heap_destroy_system PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_OPTIONS=hook_system_modules=1"
  PASS_REGULAR_EXPRESSION "${heap_destroy_regex}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;could not hook")
add_mlt_scenario(heap_native_api SOURCES heap_native_api.cpp LIBRARIES ntdll.lib
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}heap_native_api.cpp[(]16[)]: warning MLT001: 24 bytes in 1 blocks .*SCENARIO OK")
# Seven calls on a heap that does not own the block, or with free and realloc on a private heap's block.
set(wrong_heap_regex "==== mlt: 1 leak groups, 1 blocks, 88 bytes ====${location}heap_wrong_heap.cpp[(]57[)]: warning MLT001: 88 bytes in 1 blocks [^\n]*\n    heap_wrong_heap.cpp[(]57[)] main")
foreach(entry "31;40;HeapAlloc;HeapFree"
              "35;48;HeapAlloc;HeapFree"
              "39;56;HeapAlloc;HeapReAlloc"
              "43;64;malloc;HeapFree"
              "47;72;HeapAlloc;free"
              "51;80;HeapAlloc;realloc"
              "58;88;HeapAlloc;HeapFree")
  list(GET entry 0 line)
  list(GET entry 1 size)
  list(GET entry 2 kind)
  list(GET entry 3 form)
  math(EXPR alloc_line "${line} - 1")
  expect_error(wrong_heap_regex heap_wrong_heap.cpp ${line}
    "MLT003: mismatched free of ${address} [(]${size} B from ${kind} at heap_wrong_heap.cpp[(]${alloc_line}[)], freed with ${form} on a heap that does not own it[)]")
endforeach()
expect_error(wrong_heap_regex heap_wrong_heap.cpp 60
  "MLT003: mismatched free of ${address} [(]88 B from HeapAlloc at heap_wrong_heap.cpp[(]57[)], freed with HeapReAlloc on a heap that does not own it[)]")
add_mlt_scenario(heap_wrong_heap SOURCES heap_wrong_heap.cpp
  PASS_REGEX "${wrong_heap_regex}\nSummary: [^\n]* 8 errors\nSCENARIO OK")
# The debug CRT puts a header in front of its blocks, so there these pairs are real errors.
add_mlt_scenario(heap_crt_mix SOURCES heap_crt_mix.cpp CONFIGURATIONS Release
  PASS_REGEX "${clean_header}\nSummary: [^\n]*\nSCENARIO OK" FAIL_REGEX "MLT00")
# The malloc blocks are listed only if the raising calls gave the hook guard back.
add_mlt_scenario(heap_exceptions SOURCES heap_exceptions.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 3 leak groups, 3 blocks, 120 bytes ====\n[^\n]*heap_exceptions.cpp[(][0-9]+[)]: warning MLT001: 56 bytes .*heap_exceptions.cpp[(][0-9]+[)]: warning MLT001: 40 bytes .*heap_exceptions.cpp[(][0-9]+[)]: warning MLT001: 24 bytes "
  FAIL_REGEX "still inside a CRT call")
# Only the block whose nested HeapReAlloc failed is still alive and tracked.
add_mlt_scenario(heap_nested_call SOURCES heap_nested_call.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n.*SCENARIO OK")
add_mlt_scenario(heap_once SOURCES heap_once.cpp LIBRARIES ole32.lib
  PASS_REGEX "==== mlt: 2 leak groups, 2 blocks, 3,579 bytes ====\n.*heap_once.cpp[(]14[)] main\n.*heap_once.cpp[(]13[)] main\n.*SCENARIO OK")
# With Windows modules hooked too, malloc reaches the hooks of ucrtbase's own HeapAlloc import.
add_exe_test(NAME component.heap_once_system COMMAND scenario_heap_once)
set_tests_properties(component.heap_once_system PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_OPTIONS=hook_system_modules=1:max_groups=0"
  PASS_REGULAR_EXPRESSION "heap_once.cpp[(]14[)]: warning MLT001: 2,345 bytes in 1 blocks .*heap_once.cpp[(]13[)]: warning MLT001: 1,234 bytes in 1 blocks .*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;could not hook;error MLT;heap_once.cpp[(](18|20)[)];1,234 bytes[^=]*1,234 bytes")
add_mlt_scenario(heap_threads SOURCES heap_threads.cpp
  PASS_REGEX "==== mlt: 2 leak groups, 1,200 blocks, 41,600 bytes ====${location}heap_threads.cpp[(]39[)]: warning MLT001: 32,000 bytes in 800 blocks .*${location}heap_threads.cpp[(]29[)]: warning MLT001: 9,600 bytes in 400 blocks .*SCENARIO OK")
add_library(release_only_plugin SHARED release_only_plugin.cpp)
target_link_libraries(release_only_plugin PRIVATE mlt_compile_options)
keep_pdb(release_only_plugin)
add_mlt_scenario(heap_release_only SOURCES heap_release_only.cpp LIBRARIES release_only_plugin
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 300,000 bytes ====${location}release_only_plugin.cpp[(]15[)]: warning MLT001: 300,000 bytes in 1 blocks .*SCENARIO OK")
add_mlt_scenario(heap_stale_record SOURCES heap_stale_record.cpp
  PASS_REGEX "${clean_header}\nSummary: [^\n]*\nSCENARIO OK" FAIL_REGEX "MLT00")
add_mlt_scenario(heap_stale_aligned SOURCES heap_stale_aligned.cpp
  PASS_REGEX "SCENARIO OK" FAIL_REGEX "MLT00[2-9]")
set(failed_calls_regex "${clean_header}")
expect_error(failed_calls_regex heap_failed_calls.cpp 29
  "MLT003: mismatched free of ${address} [(]56 B from HeapAlloc at heap_failed_calls.cpp[(]27[)], freed with HeapFree on a heap that does not own it[)]")
expect_error(failed_calls_regex heap_failed_calls.cpp 32
  "MLT003: mismatched free of ${address} [(]56 B from HeapAlloc at heap_failed_calls.cpp[(]27[)], freed with HeapReAlloc on a heap that does not own it[)]")
expect_error(failed_calls_regex heap_failed_calls.cpp 42
  "MLT003: mismatched free of ${address} [(]72 B from HeapAlloc at heap_failed_calls.cpp[(]41[)], freed with _aligned_free on a heap that does not own it[)]")
add_mlt_scenario(heap_failed_calls SOURCES heap_failed_calls.cpp
  PASS_REGEX "${failed_calls_regex}\nSummary: [^\n]* 3 errors\nSCENARIO OK")
# The block of a heap whose end mlt missed stays listed; the malloc block shows that hooks still work.
add_mlt_scenario(heap_destroy_raise SOURCES heap_destroy_raise.cpp LIBRARIES windows_plugin
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n.*SCENARIO OK")
add_exe_test(NAME component.heap_destroy_raise_dead COMMAND scenario_heap_destroy_raise dead)
set_tests_properties(component.heap_destroy_raise_dead PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n.*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_exe_test(NAME component.heap_destroy_raise_unseen COMMAND scenario_heap_destroy_raise unseen)
set_tests_properties(component.heap_destroy_raise_unseen PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 72 bytes ====\n.*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_exe_test(NAME component.heap_destroy_raise_windows_dll
  COMMAND scenario_heap_destroy_raise unseen windows_dll)
set_tests_properties(component.heap_destroy_raise_windows_dll PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 72 bytes ====\n.*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# The thread killed inside HeapDestroy must not keep the DLL from calling it on detach.
add_library(heap_detach_plugin SHARED heap_detach_plugin.cpp)
target_link_libraries(heap_detach_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(heap_orphan_lock SOURCES heap_orphan_lock.cpp LIBRARIES heap_detach_plugin
  PASS_REGEX "SCENARIO OK\n.*heap destroyed on detach\n")
set_tests_properties(component.heap_stale_aligned component.heap_destroy_raise
  component.heap_destroy_raise_dead component.heap_destroy_raise_unseen component.heap_destroy_raise_windows_dll
  component.heap_orphan_lock PROPERTIES TIMEOUT 30)

# DbgHelp may need the loader lock, whose owner may wait for the CRT's exit lock, so exit loads the
# symbols before it takes that lock.
add_library(dll_main_plugin SHARED dll_main_plugin.cpp)
target_link_libraries(dll_main_plugin PRIVATE mlt_compile_options)
set(loader_lock_exit_report "[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 40 bytes ====${location}loader_lock_exit.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\n")
set(loader_lock_raw_report "[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\nmlt : warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    scenario_loader_lock_exit.exe[+]0x[^\n]*\nSummary: [^\n]*\n")
set(late_dll_notice "[[]mlt[]] exit report does not wait for 1 DLL[(]s[)] loaded at run time, so blocks their destructors free may be listed\n")
add_mlt_scenario(loader_lock_exit SOURCES loader_lock_exit.cpp
  PASS_REGEX "^([[]mlt[]] exit report waits for 1 DLL[^\n]*\n)?SCENARIO OK\n${loader_lock_exit_report}$")
# Every way to exit, with a plugin that the report waits for and with one it does not wait for.
function(add_loader_lock_test name modes report)
  add_checked_test(${name} scenario_loader_lock_exit ${modes})
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^${report}\n?$" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
endfunction()
add_loader_lock_test(loader_lock_exit_unawaited unawaited "${loader_lock_exit_report}SCENARIO OK\n")
# CRT frames below exit do not mean that the CRT holds its exit lock.
add_loader_lock_test(exit_in_crt_callback crt_callbacks
  "([[]mlt[]] exit report waits for 1 DLL[^\n]*\n)?SCENARIO OK\n${loader_lock_exit_report}")
add_loader_lock_test(exit_in_crt_callback_unawaited "crt_callbacks;unawaited"
  "${loader_lock_exit_report}SCENARIO OK\n")
# From here on the CRT may hang before the plugin detaches, so the report cannot wait for it.
add_loader_lock_test(unhooked_exit unhooked
  "${no_symbols_notice}${late_dll_notice}${loader_lock_raw_report}SCENARIO OK\n")
add_loader_lock_test(unhooked_exit_unawaited "unhooked;unawaited"
  "${no_symbols_notice}${loader_lock_raw_report}SCENARIO OK\n")
# The second exit has a hook, but it runs while the CRT holds its exit lock for the first.
add_loader_lock_test(exit_in_atexit nested
  "${late_dll_notice}${loader_lock_exit_report}SCENARIO OK\n")
add_loader_lock_test(exit_in_atexit_unawaited "nested;unawaited"
  "${loader_lock_exit_report}SCENARIO OK\n")
add_loader_lock_test(unhooked_exit_in_atexit "unhooked;nested"
  "${in_handler_notice}${late_dll_notice}${loader_lock_raw_report}SCENARIO OK\n")
# The program runs exit handlers without exit; the notice names the way it did that.
add_executable(scenario_exit_handlers exit_handlers.cpp)
target_link_libraries(scenario_exit_handlers PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_exit_handlers)
set(exit_handlers_notice_own_table "${in_handler_notice}")
set(exit_handlers_notice_quick_exit "${in_handler_notice}")
set(exit_handlers_notice_cexit "${no_symbols_notice}")
foreach(way own_table quick_exit cexit)
  add_exe_test(NAME component.exit_handlers_${way} COMMAND scenario_exit_handlers ${way})
  set_tests_properties(component.exit_handlers_${way} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${exit_handlers_notice_${way}}[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\nmlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n    scenario_exit_handlers.exe[+]0x[^\n]*\nSummary: [^\n]*\n$")
endforeach()
# A thread may have the plugin loaded when the exit looks for it, or load it right after that.
add_mlt_scenario(unload_loop_exit SOURCES unload_loop_exit.cpp
  PASS_REGEX "SCENARIO OK\n([[]mlt[]] exit report (waits|does not wait) for 1 DLL[^\n]*\n)?[[]mlt[]] active: .*${location}unload_loop_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: ")
add_mlt_scenario(dll_main_alloc_exit SOURCES dll_main_alloc_exit.cpp
  PASS_REGEX "SCENARIO OK\n.*${location}dll_main_alloc_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: .*\nSummary: ")
add_mlt_scenario(dll_main_exit SOURCES dll_main_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] exit was called from DllMain during mlt_report${no_symbols_end}[[]mlt[]] active: .*\nmlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    scenario_dll_main_exit.exe[+]0x.*\nSummary: ")
add_mlt_scenario(double_exit SOURCES double_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}double_exit.cpp[(][0-9]+[)]: warning MLT001: [^\n]*\n[^\n]*\nSummary: [^\n]*\n$")
# Windows can fail to list the modules while another thread loads a DLL, so mlt tries 20 times.
# Out of tries, the report says why it has no file(line), and the next one has it again.
set(module_list_leak "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}module_list_error.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\n")
add_executable(scenario_module_list_error module_list_error.cpp)
target_link_libraries(scenario_module_list_error PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_module_list_error)
foreach(failures 19 20)
  add_exe_test(NAME component.module_list_error_${failures}
    COMMAND scenario_module_list_error ${failures})
endforeach()
set_tests_properties(component.module_list_error_19 PROPERTIES
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] active: [^\n]*\n${module_list_leak}SCENARIO OK\n[[]mlt[]] active: [^\n]*\n${module_list_leak}$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
set_tests_properties(component.module_list_error_20 PROPERTIES
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] active: [^\n]*\n[[]mlt[]] DbgHelp could not list the loaded modules [(]error 0xc0000004[)], so frames may have no file[(]line[)]\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\nmlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n    scenario_module_list_error.exe[+]0x[^\n]*\nSummary: [^\n]*\nSCENARIO OK\n[[]mlt[]] active: [^\n]*\n${module_list_leak}$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# The report must not name frames of one DLL after another DLL that had the same address.
foreach(name first second)
  add_library(${name}_base_plugin SHARED fixed_base_plugin.cpp)
  target_link_libraries(${name}_base_plugin PRIVATE mlt_compile_options)
  target_link_options(${name}_base_plugin PRIVATE /BASE:0x7ff600000000 /DYNAMICBASE:NO)
  keep_pdb(${name}_base_plugin)
endforeach()
target_compile_definitions(second_base_plugin PRIVATE SECOND_PLUGIN)
add_mlt_scenario(reused_base_exit SOURCES reused_base_exit.cpp
  PASS_REGEX "SCENARIO OK\n.*leak_second <- second_base_plugin.dll[+]0x[^\n]*\n.*leak_first <- fixed_base_plugin.cpp[(][0-9]+[)] plugin_call <- .*\nSummary: ")
add_dependencies(scenario_reused_base_exit first_base_plugin second_base_plugin)
# An /MT exe has an exit lock of its own, so its report may load symbols late.
add_mlt_scenario(static_crt_exit SOURCES static_crt_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL.*${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*\nSummary: "
  FAIL_REGEX "report has no symbols" "printing a snapshot")
set_target_properties(scenario_static_crt_exit PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_options(scenario_static_crt_exit PRIVATE
  /NODEFAULTLIB:$<IF:$<CONFIG:Debug>,msvcrtd,msvcrt>)
foreach(name loader_lock_exit unload_loop_exit dll_main_alloc_exit dll_main_exit static_crt_exit)
  add_dependencies(scenario_${name} dll_main_plugin)
endforeach()
add_dependencies(scenario_loader_lock_exit no_crt_main_plugin)
set_tests_properties(component.loader_lock_exit component.unload_loop_exit
  component.dll_main_alloc_exit component.dll_main_exit component.double_exit
  component.reused_base_exit component.static_crt_exit PROPERTIES TIMEOUT 30)

# Windows DLLs only keep the records right. This one frees the table of a std::ctype.
set(msvcp_free_regex "hooked 1 modules\n${clean_header}")
expect_error(msvcp_free_regex msvcp_free.cpp 39
  "MLT003: mismatched free of ${address} [(]24 B from new${array} at msvcp_free.cpp[(]38[)], freed with free[)]")
add_mlt_scenario(msvcp_free SOURCES msvcp_free.cpp LIBRARIES mlt::new
  PASS_REGEX "${msvcp_free_regex}\nSummary: [^\n]* 1 errors\nSCENARIO OK")
# mlt takes this DLL for one below the Windows directory.
add_library(windows_plugin SHARED windows_plugin.cpp)
target_link_libraries(windows_plugin PRIVATE mlt_compile_options)
keep_pdb(windows_plugin)
# Resized blocks keep their first stack; blocks and errors of the DLL itself are never listed.
set(windows_release_regex "hooked 1 modules\n==== mlt: 6 leak groups, 6 blocks, 600,343 bytes ====")
foreach(entry "42;300,001" "22;300,000" "45;91" "25;90" "49;81" "27;80")
  list(GET entry 0 line)
  list(GET entry 1 size)
  string(APPEND windows_release_regex
    "${location}windows_dll_release.cpp[(]${line}[)]: warning MLT001: ${size} bytes in 1 blocks [^\n]*\n[^\n]*")
endforeach()
add_mlt_scenario(windows_dll_release SOURCES windows_dll_release.cpp
  LIBRARIES windows_plugin mlt::new
  PASS_REGEX "${windows_release_regex}\nSummary: [^\n]*\n.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]" "could not hook")
set(windows_resize_regex "hooked 1 modules\n==== mlt: 8 leak groups, 8 blocks, 900,347 bytes ====")
foreach(entry "50;300,005" "39;300,004" "23;300,000" "32;190" "52;52" "42;42" "34;32" "25;22")
  list(GET entry 0 line)
  list(GET entry 1 size)
  string(APPEND windows_resize_regex
    "${location}windows_dll_resize.cpp[(]${line}[)]: warning MLT001: ${size} bytes in 1 blocks [^\n]*\n[^\n]*")
endforeach()
add_mlt_scenario(windows_dll_resize SOURCES windows_dll_resize.cpp LIBRARIES windows_plugin
  PASS_REGEX "${windows_resize_regex}\nSummary: [^\n]*\n.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]")
# The rarer functions keep the first stack too.
set(windows_resize_aligned_regex "hooked 1 modules\n==== mlt: 3 leak groups, 3 blocks, 900,003 bytes ====")
foreach(entry "19;300,002" "17;300,001" "15;300,000")
  list(GET entry 0 line)
  list(GET entry 1 size)
  string(APPEND windows_resize_aligned_regex
    "${location}windows_dll_resize_aligned.cpp[(]${line}[)]: warning MLT001: ${size} bytes in 1 blocks [^\n]*\n[^\n]*")
endforeach()
add_mlt_scenario(windows_dll_resize_aligned SOURCES windows_dll_resize_aligned.cpp
  LIBRARIES windows_plugin
  PASS_REGEX "SCENARIO OK\n.*${windows_resize_aligned_regex}\nSummary: " FAIL_REGEX "MLT00[2-9]")

# Most Windows DLLs call the wrappers of the UCRT, such as _o_free, which have their own addresses.
# The SDK has an import library with these names only since version 10.0.26100.
foreach(crt ucrtbase ucrtbased)
  set(wrapper_library ${CMAKE_CURRENT_BINARY_DIR}/${crt}_wrappers.lib)
  add_custom_command(OUTPUT ${wrapper_library}
    COMMAND ${CMAKE_AR} /NOLOGO /MACHINE:X64 /NAME:${crt}.dll
            /DEF:${CMAKE_CURRENT_SOURCE_DIR}/ucrt_wrappers.def /OUT:${wrapper_library}
    DEPENDS ucrt_wrappers.def VERBATIM)
  list(APPEND wrapper_libraries ${wrapper_library})
endforeach()
add_custom_target(ucrt_wrapper_libraries DEPENDS ${wrapper_libraries})
function(use_ucrt_wrappers target)
  add_dependencies(${target} ucrt_wrapper_libraries)
  target_compile_options(${target} PRIVATE /FI${CMAKE_CURRENT_SOURCE_DIR}/ucrt_wrappers.h)
  target_link_libraries(${target} PRIVATE
    ${CMAKE_CURRENT_BINARY_DIR}/ucrtbase$<$<CONFIG:Debug>:d>_wrappers.lib)
endfunction()
# Valid _aligned_free calls that must reach the CRT. The plugin starts before mlt.dll.
add_library(aligned_plugin SHARED aligned_plugin.cpp)
target_link_libraries(aligned_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(aligned_free_valid SOURCES aligned_free_valid.cpp
  LIBRARIES aligned_plugin windows_plugin
  PASS_REGEX "${clean_header}\n.*${clean_header}\n.*SCENARIO OK" FAIL_REGEX "SCENARIO FAIL;MLT00[1-9]")
add_library(static_aligned_plugin SHARED aligned_plugin.cpp)
target_link_libraries(static_aligned_plugin PRIVATE mlt_compile_options)
use_static_crt(static_aligned_plugin)
# The debug CRTs cannot free each other's blocks.
add_mlt_scenario(aligned_free_static_crt SOURCES aligned_free_static_crt.cpp CONFIGURATIONS Release
  LIBRARIES static_aligned_plugin
  PASS_REGEX "SCENARIO OK\n.*==== mlt: 1 leak groups, 1 blocks, 3[0-9][0-9] bytes ====\n"
  FAIL_REGEX "SCENARIO FAIL;error MLT00")
# The second one lies in the directory of the program, so mlt tracks its blocks too.
foreach(plugin wrapper_windows_plugin wrapper_user_plugin)
  add_library(${plugin} SHARED windows_plugin.cpp)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  keep_pdb(${plugin})
  use_ucrt_wrappers(${plugin})
endforeach()
target_compile_definitions(wrapper_user_plugin PRIVATE OWN_PATH)
foreach(kind plain wrapper)
  set(target scenario_windows_dll_${kind}_free)
  add_executable(${target} windows_dll_free.cpp)
  target_link_libraries(${target} PRIVATE
    $<$<STREQUAL:${kind},wrapper>:wrapper_>windows_plugin mlt::mlt mlt_compile_options)
  keep_pdb(${target})
  foreach(mode free resize resize_only)
    add_exe_test(NAME component.windows_dll_${kind}_${mode} COMMAND ${target} ${mode})
    set_tests_properties(component.windows_dll_${kind}_${mode} PROPERTIES
      PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\n"
      FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[1-9]")
  endforeach()
endforeach()
add_mlt_scenario(windows_dll_wrapper_release SOURCES windows_dll_release.cpp
  LIBRARIES wrapper_windows_plugin mlt::new
  PASS_REGEX "${windows_release_regex}\nSummary: [^\n]*\n.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]" "could not hook")
add_mlt_scenario(windows_dll_wrapper_resizes SOURCES windows_dll_resize.cpp
  LIBRARIES wrapper_windows_plugin
  PASS_REGEX "${windows_resize_regex}\nSummary: [^\n]*\n.*SCENARIO OK" FAIL_REGEX "MLT00[2-9]")
add_mlt_scenario(windows_dll_wrapper_resize_aligned SOURCES windows_dll_resize_aligned.cpp
  LIBRARIES wrapper_windows_plugin
  PASS_REGEX "SCENARIO OK\n.*${windows_resize_aligned_regex}\nSummary: " FAIL_REGEX "MLT00[2-9]")
# The blocks of such a DLL are tracked, and either side may free them. Release tail-calls the wrapper.
set(wrapper_leak "${location}(windows_plugin|wrapper_pairs).cpp[(][0-9]+[)]: warning MLT001: 47 bytes in 1 blocks ")
set(wrapper_errors "MLT00[2-9]" "(windows_plugin|wrapper_pairs).cpp[(][0-9]+[)]: warning MLT001: [^\n]*4[0-6] B each" "could not hook")
add_mlt_scenario(user_dll_wrapper_pairs SOURCES wrapper_pairs.cpp LIBRARIES wrapper_user_plugin
  PASS_REGEX "SCENARIO OK\n.*, hooked 2 modules\n==== mlt: 1 leak groups, 1 blocks, 47 bytes ====${wrapper_leak}"
  FAIL_REGEX ${wrapper_errors})
add_mlt_scenario(system_dll_wrapper_pairs SOURCES wrapper_pairs.cpp LIBRARIES wrapper_windows_plugin
  ENVIRONMENT "MLT_OPTIONS=hook_system_modules=1:max_groups=0"
  PASS_REGEX "SCENARIO OK\n.*${wrapper_leak}" FAIL_REGEX ${wrapper_errors})
# The globals of a DLL that is linked to the wrappers free their blocks after the exit point.
add_library(wrapper_global_plugin SHARED global_plugin.cpp wrapper_onexit.cpp)
target_link_libraries(wrapper_global_plugin PRIVATE mlt_compile_options)
keep_pdb(wrapper_global_plugin)
use_ucrt_wrappers(wrapper_global_plugin)
add_mlt_scenario(user_dll_wrapper_global SOURCES dll_global_exit.cpp
  LIBRARIES wrapper_global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*, hooked 2 modules\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${plugin_leak}${exe_leak}\nSummary: "
  FAIL_REGEX "48 bytes" "MLT00[2-9]")

# mlt cannot write to the imports of this one, so it says so and judges no mismatch any more.
add_library(locked_windows_plugin SHARED windows_plugin.cpp)
target_compile_definitions(locked_windows_plugin PRIVATE LOCKED_IMPORTS)
target_link_libraries(locked_windows_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(windows_dll_locked SOURCES windows_dll_locked.cpp
  LIBRARIES locked_windows_plugin mlt::new
  PASS_REGEX "[[]mlt[]] could not hook [^\n]*System32.windows_plugin[.]dll\n(.*\n)?SCENARIO OK\n(.*\n)?[[]mlt[]] MLT003 is partly off: [^\n]*\n==== mlt: [^\n]* bytes [(]incomplete[)] ===="
  FAIL_REGEX "MLT00[2-9]: " "could not hook.*could not hook")
# The threads inside the DLL run on past the exit gate, and cost neither time nor a false MLT003.
add_mlt_scenario(windows_dll_exit SOURCES windows_dll_exit.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*${location}windows_dll_exit.cpp[(]91[)]: warning MLT001: 24 bytes in 1 blocks "
  FAIL_REGEX "MLT00[2-9]" "printing a snapshot" "exit report skipped")
set_tests_properties(component.windows_dll_exit PROPERTIES TIMEOUT 60)
# Another thread reuses the address of a destroyed heap before mlt drops its records.
add_mlt_scenario(windows_dll_destroy SOURCES windows_dll_destroy.cpp LIBRARIES windows_plugin
  PASS_REGEX "==== mlt: 1 leak groups, 2 blocks, 130 bytes ====${location}windows_dll_destroy.cpp[(]25[)]: warning MLT001: 130 bytes in 2 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
set_tests_properties(component.windows_dll_destroy PROPERTIES TIMEOUT 60)
add_mlt_scenario(windows_dll_destroy_again SOURCES windows_dll_destroy_again.cpp
  LIBRARIES windows_plugin
  PASS_REGEX "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\nSummary: [^\n]*\nSCENARIO OK")
set(late_header "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: ")
set(plugin_leak "${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*\n")
set(late_errors "MLT00[2-9]" "printing a snapshot" "exit report skipped")
# Calls that are still running do not hold the exit: the blocks of a destroyed heap are not listed,
# and the block of a failed HeapReAlloc still is. mlt_report prints it during exit, then exit does.
set(call_exit_report "[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 129 bytes ====${location}windows_dll_call_exit.cpp[(]81[)]: warning MLT001: 89 bytes in 1 blocks [^\n]*\n[^\n]*${plugin_leak}Summary: [^\n]*\n")
add_mlt_scenario(windows_dll_call_exit SOURCES windows_dll_call_exit.cpp
  LIBRARIES windows_plugin global_plugin
  PASS_REGEX "SCENARIO OK\n${call_exit_report}[[]mlt[]] exit report waits for 1 DLL[^\n]*\n${call_exit_report}"
  FAIL_REGEX ${late_errors})
set_tests_properties(component.windows_dll_call_exit PROPERTIES TIMEOUT 60)
# What a thread frees inside a Windows DLL once the exit gate closed is not listed.
set(late_free_regex "${late_header}7 leak groups, 7 blocks, 800,183 bytes ====")
foreach(entry "50;300,001" "42;300,000" "0;200,000" "149;51" "44;46" "43;45")
  list(GET entry 0 line)
  list(GET entry 1 size)
  set(place "${location}windows_dll_late_free.cpp[(]${line}[)]")
  # Allocated after mlt cached its symbols, at the address of a block freed late.
  if(line EQUAL 0)
    set(place "\nmlt ")
  endif()
  string(APPEND late_free_regex
    "${place}: warning MLT001: ${size} bytes in 1 blocks [^\n]*\n[^\n]*")
endforeach()
add_mlt_scenario(windows_dll_late_free SOURCES windows_dll_late_free.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "${late_free_regex}${plugin_leak}Summary: " FAIL_REGEX ${late_errors} "other threads freed")
set_tests_properties(component.windows_dll_late_free PROPERTIES TIMEOUT 60)
# Past the last entry of the log a freed block stays listed, and the report says so.
# The free of a copy at the address of one array drops the record of that array.
add_mlt_scenario(windows_dll_late_full SOURCES windows_dll_late_full.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "${late_header}3 leak groups, 17 blocks, 3,000,112 bytes ====${location}windows_dll_late_full.cpp[(]59[)]: warning MLT001: 3,000,000 bytes in 15 blocks [^\n]*\n[^\n]*${location}windows_dll_late_full.cpp[(]57[)]: warning MLT001: 72 bytes in 1 blocks [^\n]*\n[^\n]*${plugin_leak}[[]mlt[]] other threads freed more than 65,536 blocks while the process was exiting[;] some leaks listed here may be false\nSummary: "
  FAIL_REGEX ${late_errors})
set_tests_properties(component.windows_dll_late_full PROPERTIES TIMEOUT 60)
# The report says how many blocks it lacks. A block that is allocated and freed late takes no entry.
set(late_blocks_notice "[[]mlt[]] about 3 blocks that other threads allocated while the process was exiting are not listed\n")
add_mlt_scenario(static_crt_late_blocks SOURCES static_crt_late_blocks.cpp STATIC_CRT
  LIBRARIES global_plugin
  PASS_REGEX "${late_header}1 leak groups, 1 blocks, 40 bytes ====${plugin_leak}${late_blocks_notice}"
  FAIL_REGEX ${late_errors} "other threads freed")
add_exe_test(NAME component.static_crt_late_blocks_msbuild COMMAND scenario_static_crt_late_blocks)
set_tests_properties(component.static_crt_late_blocks_msbuild PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGULAR_EXPRESSION "warning MLT001: 40 bytes in 1 blocks [^\n]*\n${late_blocks_notice}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;other threads freed")
# A thread is suspended while it holds the lock of the log: the exiting thread goes on without it.
set(late_lock_notice "[[]mlt[]] a stopped thread held an mlt lock, so mlt missed some frees while the process was exiting[;] some leaks listed here may be false\n")
add_mlt_scenario(windows_dll_late_lock SOURCES windows_dll_late_lock.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: .*${late_lock_notice}Summary: .*[[]mlt[]] a thread did not release an mlt lock in time[;] printing a snapshot "
  FAIL_REGEX "exit report skipped" "MLT00[2-9]: ")
use_lock_holder(scenario_windows_dll_late_lock)
# The same thread runs on afterwards, but its old entries no longer touch the records.
add_exe_test(NAME component.windows_dll_late_lock_resumed
  COMMAND scenario_windows_dll_late_lock resume)
set_tests_properties(component.windows_dll_late_lock_resumed PROPERTIES
  PASS_REGULAR_EXPRESSION "resumed\n[[]mlt[]] active: .* 200,000 bytes in 1 blocks .*${late_lock_notice}Summary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;printing a snapshot;MLT00[2-9]: ")
set_tests_properties(component.windows_dll_late_lock component.windows_dll_late_lock_resumed
  PROPERTIES TIMEOUT 60)
# ExitProcess kills a thread that frees in a Windows DLL, which must not hold a registry lock then.
add_mlt_scenario(windows_dll_end_process SOURCES windows_dll_end_process.cpp
  LIBRARIES windows_plugin
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] process ended without running atexit[;] report has no symbols\n[[]mlt[]] active: .*24 bytes in 1 blocks "
  FAIL_REGEX "printing a snapshot" "exit report skipped" "provisional")
use_lock_holder(scenario_windows_dll_end_process)
set_tests_properties(component.windows_dll_end_process PROPERTIES TIMEOUT 60)
# Without the exit object, mlt learns of the end only where the CRT itself calls ExitProcess.
add_executable(scenario_windows_dll_end_no_object windows_dll_end_process.cpp)
target_compile_definitions(scenario_windows_dll_end_no_object PRIVATE NO_EXIT_OBJECT)
target_link_libraries(scenario_windows_dll_end_no_object PRIVATE windows_plugin mlt::mlt
  mlt_compile_options)
keep_pdb(scenario_windows_dll_end_no_object)
use_lock_holder(scenario_windows_dll_end_no_object)
foreach(end return exit)
  add_exe_test(NAME component.windows_dll_end_${end}
    COMMAND scenario_windows_dll_end_no_object ${end})
  set_tests_properties(component.windows_dll_end_${end} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] no exit hook in the exe[;] report has no symbols\n[[]mlt[]] active: .*24 bytes in 1 blocks "
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;printing a snapshot;exit report skipped;provisional")
endforeach()
add_exe_test(NAME component.watch_no_exit_object COMMAND scenario_windows_dll_end_no_object return)
set_tests_properties(component.watch_no_exit_object PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_WATCH_PIPE=mlt_watch_test_without_pipe"
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] mlt_watch cannot follow this program: the exe must link mlt and load mlt.dll when it starts\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# A DLL destructor waits for a lock that a killed thread holds, so Windows ends the process at once.
# mlt then prints the report it took before the destructors, which still lists the 48 B block.
add_library(lock_waiting_plugin SHARED lock_waiting_plugin.cpp)
target_link_libraries(lock_waiting_plugin PRIVATE mlt_compile_options)
keep_pdb(lock_waiting_plugin)
foreach(name trapped_exit trapped_exit_static_crt trapped_exit_late_mlt)
  add_executable(scenario_${name} trapped_exit.cpp)
  target_link_libraries(scenario_${name} PRIVATE lock_waiting_plugin mlt_compile_options)
  keep_pdb(scenario_${name})
endforeach()
target_link_libraries(scenario_trapped_exit PRIVATE mlt::mlt)
target_link_libraries(scenario_trapped_exit_static_crt PRIVATE mlt::mlt)
set_target_properties(scenario_trapped_exit_static_crt PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_options(scenario_trapped_exit_static_crt PRIVATE
  /NODEFAULTLIB:$<IF:$<CONFIG:Debug>,msvcrtd,msvcrt>)
# This exe has no exit hook, and calls FreeLibrary for mlt.dll before the trap is set.
target_compile_definitions(scenario_trapped_exit_late_mlt PRIVATE LATE_MLT)
add_dependencies(scenario_trapped_exit_late_mlt mlt)

set(waits_notice "[[]mlt[]] exit report waits for 1 DLL[(]s[)] to finish their destructors\n")
set(provisional_notice "[[]mlt[]] provisional exit report, taken before DLL destructors ran, so blocks they free may be listed[;] Windows is ending the process, because a terminated thread holds a lock\n")
# name, scenario, arguments, output between SCENARIO OK and the provisional report, first stack
function(add_trapped_exit_test name scenario arguments notices report)
  add_test(NAME component.trapped_${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_${scenario}>
            "-Dscenario_argument=${arguments}" -Dexpected_exit_code=7 "-Dexit_message="
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  # A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
  set_tests_properties(component.trapped_${name} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${notices}${provisional_notice}[[]mlt[]] active: [^\n]*\n${report}"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;plugin detached;Summary: .*Summary: ")
endfunction()
set(plugin_file "lock_waiting_plugin.cpp[(][0-9]+[)]: warning MLT001: ")
set(three_leaks "==== mlt: 3 leak groups, 3 blocks, 112 bytes ====")
unsure_warning(warning scenario_trapped_exit_static_crt.exe "this report has no symbols")
by_config(static_crt_leaks "${three_leaks}" "${warning}==== mlt: [^\n]* bytes ====")
# The 24 B of the exe are there too, with a note when the header of the debug heap cannot name them.
set(static_crt_leak_note "\n(.*\n)?mlt : warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]$<IF:${is_debug},,[;] may belong to the C runtime>\n")
set(with_symbols "${location}${plugin_file}48 bytes in 1 blocks ")
set(without_symbols "\nmlt : warning MLT001: 48 bytes in 1 blocks [(]48 B each[)]\n    lock_waiting_plugin.dll[+]0x")
foreach(end return exit thread_local)
  add_trapped_exit_test(${end} trapped_exit ${end}
    "${waits_notice}" "${three_leaks}${with_symbols}")
endforeach()
foreach(end _exit _Exit quick_exit ExitProcess plugin unhooked__exit)
  add_trapped_exit_test(${end} trapped_exit ${end}
    "${no_atexit_notice}${waits_notice}" "${three_leaks}${without_symbols}")
endforeach()
# The same functions, returned by GetProcAddress or called by a DLL that loads after mlt.dll.
add_library(late_exit_plugin SHARED late_exit_plugin.cpp)
target_link_libraries(late_exit_plugin PRIVATE mlt_compile_options)
keep_pdb(late_exit_plugin)
add_dependencies(scenario_trapped_exit late_exit_plugin)
add_trapped_exit_test(looked_up_exit trapped_exit "exit$<SEMICOLON>looked_up"
  "${waits_notice}" "${three_leaks}${with_symbols}")
string(REPLACE "1 DLL" "2 DLL" two_dlls_notice "${waits_notice}")
add_trapped_exit_test(late_dll_exit trapped_exit "exit$<SEMICOLON>late_dll"
  "${two_dlls_notice}" "${three_leaks}${with_symbols}")
foreach(end _exit _Exit quick_exit)
  add_trapped_exit_test(looked_up_${end} trapped_exit "${end}$<SEMICOLON>looked_up"
    "${no_atexit_notice}${waits_notice}" "${three_leaks}${without_symbols}")
endforeach()
foreach(end _exit _Exit quick_exit ExitProcess)
  add_trapped_exit_test(late_dll_${end} trapped_exit "${end}$<SEMICOLON>late_dll"
    "${no_atexit_notice}${waits_notice}" "${three_leaks}${without_symbols}")
endforeach()
foreach(end return exit)
  add_trapped_exit_test(static_crt_${end} trapped_exit_static_crt ${end}
    "${waits_notice}" "${three_leaks}${with_symbols}")
endforeach()
foreach(end _exit _Exit quick_exit ExitProcess plugin)
  add_trapped_exit_test(static_crt_${end} trapped_exit_static_crt ${end}
    "${no_atexit_notice}${waits_notice}"
    "${static_crt_leaks}${without_symbols}[^\n]*${static_crt_leak_note}")
endforeach()
# A CRT that loads after mlt.dll gets the same hook of its ExitProcess import.
add_test(NAME component.trapped_late_crt CONFIGURATIONS Release
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_trapped_exit>
          -Dscenario_argument=late_crt -Dexpected_exit_code=7 "-Dexit_message="
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.trapped_late_crt PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${no_atexit_notice}${waits_notice}${provisional_notice}[[]mlt[]] active: [^\n]*\n${three_leaks}${without_symbols}"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;plugin detached;Summary: .*Summary: ")
# The CRT's own functions, called through a pointer, still end in its import of ExitProcess.
foreach(end return ExitProcess unhooked_exit unhooked__exit)
  add_trapped_exit_test(late_mlt_${end} trapped_exit_late_mlt ${end}
    "[[]mlt[]] no exit hook in the exe[;] report has no symbols\n${waits_notice}"
    "${three_leaks}${without_symbols}")
endforeach()
add_trapped_exit_test(unhooked_exit trapped_exit unhooked_exit
  "${no_symbols_notice}${waits_notice}" "${three_leaks}${without_symbols}")
add_trapped_exit_test(child trapped_exit "return$<SEMICOLON>child"
  "${waits_notice}child ended\n" "${three_leaks}${with_symbols}")
# The provisional report follows report=msbuild as well, and an empty one says so.
function(add_trapped_msbuild_test name arguments options report)
  add_test(NAME component.trapped_ExitProcess_${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_trapped_exit>
            "-Dscenario_argument=${arguments}" -Dexpected_exit_code=7 -Dany_output=1
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.trapped_ExitProcess_${name} PROPERTIES TIMEOUT 30
    ENVIRONMENT "MLT_OPTIONS=${options}"
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${no_atexit_notice}${waits_notice}${provisional_notice}${report}\n+$"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
endfunction()
add_trapped_msbuild_test(msbuild ExitProcess "report=msbuild"
  "mlt : warning MLT001: 48 bytes [^\n]*\nmlt : warning MLT001: 40 bytes [^\n]*\nmlt : warning MLT001: 24 bytes [^\n]*")
add_trapped_msbuild_test(msbuild_clean "ExitProcess$<SEMICOLON>no_leak" "report=msbuild"
  "[[]mlt[]] no leaks")
# A report that min_bytes empties must not say that there are no leaks.
hidden_by_min_bytes(trapped_two_hidden 2 2 64)
add_trapped_msbuild_test(min_bytes ExitProcess "report=msbuild:min_bytes=41"
  "mlt : warning MLT001: 48 bytes [^\n]*\n${trapped_two_hidden}")
add_trapped_msbuild_test(min_bytes_hides_all ExitProcess "report=msbuild:min_bytes=49"
  "${all_hidden}")
# With no lock to wait for, the DLL still detaches and only the usual report is printed.
foreach(end return ExitProcess)
  add_test(NAME component.untrapped_${end}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_trapped_exit>
            "-Dscenario_argument=${end}$<SEMICOLON>no_lock$<SEMICOLON>child"
            -Dexpected_exit_code=7 "-Dexit_message="
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.untrapped_${end} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "${waits_notice}child ended\nplugin detached\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====\n"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;provisional;Summary: .*Summary: ")
endforeach()

# mlt leaves code it does not know alone, says so once and still prints the usual report.
set(unknown_code_notice "[[]mlt[]] NtTerminateProcess has unknown code, so mlt does not patch it[;] the exit report can be lost\n")
set(changed_code_prefix_return "${unknown_code_notice}${waits_notice}")
set(changed_code_prefix_ExitProcess "${unknown_code_notice}${no_atexit_notice}${waits_notice}")
foreach(end return ExitProcess)
  add_test(NAME component.changed_code_${end}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_trapped_exit>
            "-Dscenario_argument=${end}$<SEMICOLON>no_lock$<SEMICOLON>changed_code"
            -Dexpected_exit_code=7 "-Dexit_message="
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.changed_code_${end} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${changed_code_prefix_${end}}code unchanged\nplugin detached\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====\n.*40 bytes in 1 blocks .*24 bytes in 1 blocks .*\nSummary: "
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;provisional;unknown code.*unknown code;Summary: .*Summary: ")
endforeach()

# The process ends while mlt still formats the late report, so none of it is printed yet.
add_trapped_exit_test(in_report trapped_exit "return$<SEMICOLON>no_lock$<SEMICOLON>in_report"
  "${waits_notice}plugin detached\n" "${three_leaks}${with_symbols}")
set_property(TEST component.trapped_in_report PROPERTY
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;Summary: .*Summary: ")
# A debugger gets the notice too, then the leaks that the DLL was about to free.
add_exe_test(NAME component.trapped_debugger
  COMMAND debugger_output $<TARGET_FILE:scenario_trapped_exit> return)
add_exe_test(NAME component.trapped_debugger_cut
  COMMAND debugger_output $<TARGET_FILE:scenario_trapped_exit> return many_leaks)
set_tests_properties(component.trapped_debugger PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=debugger_output=1"
  PASS_REGULAR_EXPRESSION "^${provisional_notice}[[]mlt[]] active: [^\n]*\n${three_leaks}${with_symbols}.*\nSummary: [^\n]*\nprogram exited with 7\n")
set_tests_properties(component.trapped_debugger_cut PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=debugger_output=1:max_groups=0"
  PASS_REGULAR_EXPRESSION "^${provisional_notice}[[]mlt[]] active: .*\n[[]mlt[]] snapshot cut at its size limit[;] lower max_groups to fit it\nprogram exited with 7\n")
set_tests_properties(component.trapped_debugger component.trapped_debugger_cut PROPERTIES
  TIMEOUT 60 FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;provisional.*provisional;Summary: .*Summary: ")
# The program ends itself with the status of an orphaned lock, before Windows ends it: no report.
add_test(NAME component.untrapped_self_end
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_trapped_exit>
          "-Dscenario_argument=return$<SEMICOLON>no_lock$<SEMICOLON>self_end"
          "-Dexpected_exit_code=Exit code 0xc000004b"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.untrapped_self_end PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "^SCENARIO OK\n" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;[[]mlt[]]")
# A DLL that detaches after the exit report waits for the lock; the report must not come twice.
add_executable(scenario_late_detach_exit late_detach_exit.cpp)
target_link_libraries(scenario_late_detach_exit PRIVATE late_detach_plugin mlt::mlt global_plugin
  mlt_compile_options)
foreach(end return ExitProcess)
  add_exe_test(NAME component.late_detach_${end} COMMAND scenario_late_detach_exit ${end})
  set_tests_properties(component.late_detach_${end} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "\nSummary: [^\n]*\nlate plugin waits\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;provisional;ended the process;Summary: .*Summary: ")
endforeach()
# Another thread ends the process while mlt prints the report line by line.
add_mlt_scenario(interrupted_exit SOURCES interrupted_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== [^\n]*\nlate plugin waits\n\n[[]mlt[]] Windows ended the process while mlt was printing: a terminated thread holds a lock[;] the report above is not complete\n$")
add_dependencies(scenario_interrupted_exit late_detach_plugin)

# Without the DLLs mlt loads at start, DbgHelp would wait forever for the locale lock.
foreach(name held_locale_exit held_locale_exit_static_crt)
  add_mlt_scenario(${name} SOURCES held_locale_exit.cpp
    PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: .*\nSummary: ")
endforeach()
set_target_properties(scenario_held_locale_exit_static_crt PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
target_link_options(scenario_held_locale_exit_static_crt PRIVATE
  /NODEFAULTLIB:$<IF:$<CONFIG:Debug>,msvcrtd,msvcrt>)

# In a directory of its own, since the DLL names would mislead the other scenarios.
set(own_dbghelp_dir "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/own_dbghelp")
add_mlt_scenario(own_dbghelp_exit SOURCES own_dbghelp_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] exit report waits for 2 DLL[^\n]*\n[[]mlt[]] active: .*${location}own_dbghelp_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks ")
foreach(file dbghelp dbgcore)
  add_library(own_${file} SHARED own_dbghelp.cpp)
  target_link_libraries(own_${file} PRIVATE mlt_compile_options)
  set_target_properties(own_${file} PROPERTIES OUTPUT_NAME ${file}
    RUNTIME_OUTPUT_DIRECTORY "${own_dbghelp_dir}" ARCHIVE_OUTPUT_DIRECTORY "${own_dbghelp_dir}")
  add_dependencies(scenario_own_dbghelp_exit own_${file})
endforeach()
set_target_properties(scenario_own_dbghelp_exit PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${own_dbghelp_dir}")
set_tests_properties(component.own_dbghelp_exit PROPERTIES
  ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:mlt>")
set_tests_properties(component.interrupted_exit
  component.held_locale_exit component.held_locale_exit_static_crt component.own_dbghelp_exit
  PROPERTIES TIMEOUT 30)

# A thread that owns a lock of its static CRT when the exit gate closes must run on, or the exit
# waits two seconds for it. What it frees from then on is not listed, however much that is.
add_executable(scenario_static_crt_busy_exit static_crt_busy_exit.cpp)
target_link_libraries(scenario_static_crt_busy_exit PRIVATE global_plugin mlt::mlt
  mlt_compile_options)
use_static_crt(scenario_static_crt_busy_exit)
keep_pdb(scenario_static_crt_busy_exit)
add_executable(repeat_exit repeat_exit.cpp)
target_link_libraries(repeat_exit PRIVATE mlt_compile_options dbghelp)
target_compile_definitions(repeat_exit PRIVATE
  BUSY_EXIT_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/static_crt_busy_exit.cpp")
foreach(work setlocale printf allocate)
  # The debug CRT itself can crash when another thread uses it during exit, with or without mlt.
  set(configurations Debug Release RelWithDebInfo MinSizeRel)
  if(NOT work STREQUAL "allocate")
    list(REMOVE_ITEM configurations Debug)
  endif()
  # The killed thread can leave what it holds in the report. With setlocale Windows also often ends
  # the process early, for the locale lock that the thread owns.
  set(expected "busy")
  if(work STREQUAL "printf")
    set(expected "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====")
  endif()
  add_exe_test(NAME component.static_crt_busy_${work}
    COMMAND repeat_exit 5 1900 "${expected}"
            $<TARGET_FILE:scenario_static_crt_busy_exit> ${work}
    CONFIGURATIONS ${configurations})
  set_tests_properties(component.static_crt_busy_${work} PROPERTIES TIMEOUT 90
    PASS_REGULAR_EXPRESSION "REPEAT OK"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9];other threads freed;printing a snapshot")
  if(work STREQUAL "printf")
    continue()
  endif()
  set_tests_properties(component.static_crt_busy_${work} PROPERTIES
    ENVIRONMENT "MLT_OPTIONS=max_groups=0")
  # The check must still see a leak too many or too few.
  foreach(fault extra_leak no_plugin_leak no_exe_leak)
    add_exe_test(NAME component.static_crt_busy_${work}_${fault}
      COMMAND repeat_exit 5 1900 "${expected}"
              $<TARGET_FILE:scenario_static_crt_busy_exit> ${work} ${fault}
      CONFIGURATIONS ${configurations})
    set_tests_properties(component.static_crt_busy_${work}_${fault} PROPERTIES TIMEOUT 90
      ENVIRONMENT "MLT_OPTIONS=max_groups=0"
      PASS_REGULAR_EXPRESSION "5 runs, 0 slow, 5 without the right report, 0 bad exits")
  endforeach()
endforeach()
# Only the number of reports with a held block tells whether mlt still sees what the thread frees and
# resizes during the exit. That takes many runs, so their time is left to the test above.
add_exe_test(NAME component.static_crt_busy_allocate_rate
  COMMAND repeat_exit 60 15000 busy_rate $<TARGET_FILE:scenario_static_crt_busy_exit> allocate)
set_tests_properties(component.static_crt_busy_allocate_rate PROPERTIES TIMEOUT 90
  ENVIRONMENT "MLT_OPTIONS=max_groups=0"
  PASS_REGULAR_EXPRESSION "REPEAT OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9];other threads freed;printing a snapshot")
# Any CRT frees the stream at exit while the thread still prints, with or without mlt.
set_tests_properties(component.static_crt_busy_printf PROPERTIES
  ENVIRONMENT "REPEAT_EXIT_CRT_CRASHES=1")
add_exe_test(NAME component.expand_during_exit
  COMMAND repeat_exit 10 15000 "${expanded_block_header}"
          $<TARGET_FILE:scenario_expand_during_report> exit)
set_tests_properties(component.expand_during_exit PROPERTIES TIMEOUT 90
  PASS_REGULAR_EXPRESSION "REPEAT OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9]")
# A block that a thread resizes has no record until the call returns, so the report must wait for it.
add_executable(scenario_resize_during_exit resize_during_exit.cpp)
target_link_libraries(scenario_resize_during_exit PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_resize_during_exit)
add_executable(scenario_resize_during_exit_static_crt resize_during_exit.cpp)
target_link_libraries(scenario_resize_during_exit_static_crt PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_resize_during_exit_static_crt)
use_static_crt(scenario_resize_during_exit_static_crt)
add_executable(scenario_resize_during_exit_windows_dll resize_during_exit.cpp)
target_compile_definitions(scenario_resize_during_exit_windows_dll PRIVATE WITH_WINDOWS_PLUGIN)
target_link_libraries(scenario_resize_during_exit_windows_dll PRIVATE windows_plugin mlt::mlt
  mlt_compile_options)
keep_pdb(scenario_resize_during_exit_windows_dll)
function(add_resize_test name target expected runs)
  set(longest_ms 15000)
  if("stuck" IN_LIST ARGN)
    set(longest_ms 5000)
  endif()
  add_exe_test(NAME component.${name}
    COMMAND repeat_exit ${runs} ${longest_ms} "${expected}" $<TARGET_FILE:${target}> ${ARGN})
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 90
    ENVIRONMENT "REPEAT_EXIT_REJECTED=some leaks listed here may be false"
    PASS_REGULAR_EXPRESSION "REPEAT OK"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9]")
endfunction()
foreach(function realloc _aligned_realloc HeapReAlloc)
  add_resize_test(resize_during_exit_${function} scenario_resize_during_exit
    "${expanded_block_header}" 10 ${function})
endforeach()
foreach(function realloc _recalloc _aligned_realloc _expand HeapReAlloc)
  set(expected "${expanded_block_header}")
  if(function STREQUAL "_aligned_realloc")
    # A static CRT copies into a new block, so both may be alive, in one group or in two.
    set(expected "==== mlt: ")
  endif()
  add_resize_test(resize_during_exit_static_crt_${function} scenario_resize_during_exit_static_crt
    "${expected}" 10 ${function})
endforeach()
set_tests_properties(component.resize_during_exit_static_crt__aligned_realloc PROPERTIES
  ENVIRONMENT "REPEAT_EXIT_REJECTED===== mlt: 0 leak groups")
# The debug CRT may crash or hang on a thread inside _expand when it closes its heap, mlt or not.
set_property(TEST component.resize_during_exit_static_crt__expand APPEND PROPERTY
  ENVIRONMENT "$<$<CONFIG:Debug>:REPEAT_EXIT_CRT_CRASHES=1>")
foreach(function realloc _recalloc _aligned_realloc _expand HeapReAlloc)
  add_resize_test(resize_during_exit_windows_dll_${function}
    scenario_resize_during_exit_windows_dll "${expanded_block_header}" 10 ${function})
endforeach()
# A thread stuck in the CRT delays the report by one second, but must not stop it.
add_resize_test(resize_during_exit_stuck scenario_resize_during_exit "${expanded_block_header}" 3
  realloc stuck)
add_resize_test(resize_during_exit_static_crt_stuck scenario_resize_during_exit_static_crt
  "${expanded_block_header}" 3 realloc stuck)
add_executable(scenario_clean_exit_static_crt clean_exit.cpp)
target_link_libraries(scenario_clean_exit_static_crt PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_clean_exit_static_crt)
use_static_crt(scenario_clean_exit_static_crt)
add_resize_test(clean_exit_static_crt scenario_clean_exit_static_crt
  "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====" 10)
# The gate has closed, so mlt_report must say that it does not know the new block.
set(late_report "Summary: [^\n]*\n[[]mlt[]] active: [^\n]*\n${clean_header}\n")
set(late_note "[[]mlt[]] the process is exiting[;] this report may miss blocks that other threads allocated since then\n")
add_mlt_scenario(report_after_exit SOURCES report_after_exit.cpp STATIC_CRT
  PASS_REGEX "${late_report}(${crt_line})?Summary: " FAIL_REGEX "this report may miss")
add_exe_test(NAME component.report_after_exit_leak COMMAND scenario_report_after_exit leak)
set_tests_properties(component.report_after_exit_leak PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_report}${late_note}(${crt_line})?Summary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
set_tests_properties(component.report_after_exit component.report_after_exit_leak PROPERTIES
  TIMEOUT 30)
# Without the exit object the exe tells mlt of its end only through its own import of ExitProcess.
# A call that is still counted there would cost one second.
foreach(scenario static_crt_busy_exit windows_dll_end_process)
  set(target scenario_${scenario}_no_object_mt)
  add_executable(${target} ${scenario}.cpp)
  target_compile_definitions(${target} PRIVATE NO_EXIT_OBJECT)
  target_link_libraries(${target} PRIVATE global_plugin windows_plugin mlt::mlt mlt_compile_options)
  use_static_crt(${target})
  keep_pdb(${target})
endforeach()
add_exe_test(NAME component.static_crt_end_busy
  COMMAND repeat_exit 5 1000 "24 bytes in 1 blocks (24 B each)"
          $<TARGET_FILE:scenario_static_crt_busy_exit_no_object_mt> allocate)
set_tests_properties(component.static_crt_end_busy PROPERTIES TIMEOUT 90
  PASS_REGULAR_EXPRESSION "REPEAT OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT00[2-9];provisional;printing a snapshot;skipped")
# A debug CRT clears its heap handle and deletes its locks while other threads still use them.
add_library(static_crt_fls_plugin SHARED static_crt_fls_plugin.cpp)
target_link_libraries(static_crt_fls_plugin PRIVATE mlt_compile_options)
use_static_crt(static_crt_fls_plugin)
add_mlt_scenario(static_crt_closing SOURCES static_crt_closing.cpp LIBRARIES static_crt_fls_plugin
  STATIC_CRT
  PASS_REGEX "SCENARIO OK\n.*==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\n" FAIL_REGEX "MLT00[2-9]")
# The lock holder knows a block by the address that malloc returns, so not in a debug CRT.
use_lock_holder(scenario_windows_dll_end_process_no_object_mt)
foreach(end return exit)
  add_exe_test(NAME component.static_crt_end_${end}
    COMMAND scenario_windows_dll_end_process_no_object_mt ${end}
    CONFIGURATIONS Release RelWithDebInfo MinSizeRel)
  set_tests_properties(component.static_crt_end_${end} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] no exit hook in the exe[;] report has no symbols\n[[]mlt[]] active: .*24 bytes in 1 blocks "
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;printing a snapshot;exit report skipped;provisional")
endforeach()

# Past the exit gate the exiting thread uses mlt while a suspended thread holds one of its locks. It
# waits once, then goes on untracked, so the exit prints the snapshot even if the lock is free again.
add_executable(scenario_suspended_lock_exit suspended_lock_exit.cpp)
target_link_libraries(scenario_suspended_lock_exit PRIVATE windows_plugin global_plugin mlt::mlt
  mlt_compile_options ntdll)
keep_pdb(scenario_suspended_lock_exit)
use_lock_holder(scenario_suspended_lock_exit)
set(held_lock_snapshot "[[]mlt[]] a thread did not release an mlt lock in time[;] printing a snapshot [^\n]*\n.*${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*\nSummary: ")
foreach(arguments "shard;destructor;malloc" "shard;destructor;free" "shard;destructor;windows_free"
        "shard;atexit;malloc" "shard;atexit;free" "shard;atexit;windows_free"
        "shard;loader_lock;free" "depot;destructor;malloc" "shard;destructor;free;resume")
  list(JOIN arguments "_" name)
  add_exe_test(NAME component.suspended_${name} COMMAND scenario_suspended_lock_exit ${arguments})
  set_tests_properties(component.suspended_${name} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${held_lock_snapshot}"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;MLT00[2-9]: ;Summary: .*Summary: ")
endforeach()
foreach(lock shard depot)
  add_exe_test(NAME component.suspended_${lock}_late_report
    COMMAND scenario_suspended_lock_exit ${lock} destructor report)
  set_tests_properties(component.suspended_${lock}_late_report PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^[[]mlt[]] report skipped: a thread did not release an mlt lock in time\nSCENARIO OK\n${held_lock_snapshot}"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;Summary: .*Summary: ")
endforeach()
# An incremental link keeps imports that are no longer used, so this needs the release build.
add_mlt_scenario(unwind_free_hooks SOURCES unwind_free_hooks.cpp LIBRARIES mlt_iat_patch
  CONFIGURATIONS Release
  PASS_REGEX "SCENARIO OK")
# The lock is held since before the exit gate closed, so there is no snapshot either: since before
# main returned, or since an early atexit handler. Without a user DLL no gate closes at all.
add_executable(scenario_suspended_lock_no_dll suspended_lock_exit.cpp)
target_compile_definitions(scenario_suspended_lock_no_dll PRIVATE NO_USER_DLL)
add_executable(scenario_suspended_lock_no_object suspended_lock_exit.cpp)
target_compile_definitions(scenario_suspended_lock_no_object PRIVATE NO_USER_DLL NO_EXIT_OBJECT)
foreach(target scenario_suspended_lock_no_dll scenario_suspended_lock_no_object)
  target_link_libraries(${target} PRIVATE windows_plugin mlt::mlt mlt_compile_options ntdll)
  keep_pdb(${target})
  use_lock_holder(${target})
endforeach()
# Even without the bounded wait, exit_shard_unhooked_exit does not hang in Release: with a user DLL
# and no debug CRT, mlt.dll prints when it detaches, after Windows killed the suspended thread.
# no_dll_shard_unhooked_exit reads the records at the exit point in both configurations.
foreach(arguments "exit;shard;return;malloc" "exit;shard;return;free" "exit;depot;return;malloc"
        "exit;shard;early_atexit;free" "exit;depot;early_atexit;malloc"
        "exit;shard;unhooked_exit;free" "no_dll;shard;return;free"
        "no_dll;shard;early_atexit;free" "no_dll;depot;early_atexit;malloc"
        "no_dll;shard;unhooked_exit;free" "no_object;shard;return;malloc"
        "no_object;shard;return;free")
  list(POP_FRONT arguments exe)
  list(JOIN arguments "_" name)
  add_exe_test(NAME component.suspended_${exe}_${name}
    COMMAND scenario_suspended_lock_${exe} ${arguments})
  set_tests_properties(component.suspended_${exe}_${name} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] exit report skipped: a thread did not release an mlt lock in time\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;Summary: ")
endforeach()
# Once mlt has given up, HeapDestroy must not wait for the lock of the heap table either.
foreach(exe exit no_dll)
  add_exe_test(NAME component.suspended_${exe}_shard_return_heap
    COMMAND scenario_suspended_lock_${exe} shard return heap)
  set_tests_properties(component.suspended_${exe}_shard_return_heap PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] exit report skipped: a thread did not release an mlt lock in time\nheap destroyed\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;Summary: ")
endforeach()
# FreeLibrary prints the report that waited for the DLL while the lock is held for good.
add_exe_test(NAME component.suspended_unload COMMAND scenario_delay_load_exit stuck)
set_tests_properties(component.suspended_unload PROPERTIES TIMEOUT 60
  PASS_REGULAR_EXPRESSION "^[[]mlt[]] a thread did not release an mlt lock in time[;] printing a snapshot [^\n]*\n.*${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*\nSummary: [^\n]*\nSCENARIO OK\n$"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;Summary: .*Summary: ")
# No thread is suspended here, so many busy threads must not cost the report.
add_mlt_scenario(busy_threads_exit SOURCES busy_threads_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: .* 24 bytes in 1 blocks .*\nSummary: "
  FAIL_REGEX "report skipped" "printing a snapshot")
use_lock_holder(scenario_busy_threads_exit)
add_exe_test(NAME component.busy_threads_exit_one_stack COMMAND scenario_busy_threads_exit one_stack)
set_tests_properties(component.busy_threads_exit_one_stack PROPERTIES
  PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] active: .* 24 bytes in 1 blocks .*\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;report skipped;printing a snapshot")
set_tests_properties(component.busy_threads_exit component.busy_threads_exit_one_stack
  PROPERTIES TIMEOUT 60)
# A thread that never leaves mlt_report costs the exit 10 seconds, the symbols and the copy for the
# debugger, not the report.
add_executable(scenario_stuck_report_exit stuck_report_exit.cpp)
target_link_libraries(scenario_stuck_report_exit PRIVATE mlt::mlt mlt_compile_options)
add_executable(scenario_stuck_report_exit_dll stuck_report_exit.cpp)
target_compile_definitions(scenario_stuck_report_exit_dll PRIVATE USER_DLL)
target_link_libraries(scenario_stuck_report_exit_dll PRIVATE global_plugin mlt::mlt
  mlt_compile_options)
foreach(suffix "" _dll)
  keep_pdb(scenario_stuck_report_exit${suffix})
  foreach(moment main atexit)
    set(name component.stuck_report_${moment}${suffix})
    set(argument "")
    if(moment STREQUAL atexit)
      set(argument atexit)
    endif()
    add_exe_test(NAME ${name} COMMAND scenario_stuck_report_exit${suffix} ${argument})
    set_tests_properties(${name} PROPERTIES TIMEOUT 60
      PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] another thread did not finish mlt_report in time${no_symbols_end}([[]mlt[]] exit report waits for 1 DLL[^\n]*\n)?[[]mlt[]] active: .*\nmlt : warning MLT001: 24,000 bytes in 1 blocks [^\n]*\n    scenario_stuck_report_exit${suffix}.exe[+]0x.*\nSummary: "
      FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;exit report skipped;printing a snapshot;Summary: .*Summary: ")
  endforeach()
endforeach()

# main ends with ExitThread and the process then exits on a thread whose thread_locals are gone. The
# exit code stays that of the last thread, and the report lists every leak and nothing else.
add_library(dll_main_free_plugin SHARED dll_main_free_plugin.cpp)
add_library(static_dll_main_free_plugin SHARED dll_main_free_plugin.cpp)
use_static_crt(static_dll_main_free_plugin)
foreach(plugin dll_main_free_plugin static_dll_main_free_plugin)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  keep_pdb(${plugin})
endforeach()
function(add_last_thread_tests name report)
  cmake_parse_arguments(PARSE_ARGV 2 last "" "" "LIBRARIES;FAIL_REGEX")
  set(target scenario_last_thread_${name})
  add_executable(${target} last_thread_exit.cpp)
  # The library that is linked first starts first.
  target_link_libraries(${target} PRIVATE ${last_LIBRARIES} mlt_compile_options)
  if(NOT name STREQUAL "exe")
    target_compile_definitions(${target} PRIVATE USER_DLL)
  endif()
  keep_pdb(${target})
  add_test(NAME component.last_thread_${name}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}> -Dexpected_exit_code=7
            "-Dexit_message=process ended without running atexit"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.last_thread_${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "${report}"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-6];${last_FAIL_REGEX}")
  add_test(NAME component.last_thread_${name}_disabled
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}> -Dexpected_exit_code=7
            -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.last_thread_${name}_disabled PROPERTIES
    ENVIRONMENT "MLT_OPTIONS=enabled=0"
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n+$" FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
endfunction()
add_last_thread_tests(exe
  "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\nmlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n    scenario_last_thread_exe.exe[+]0x[^\n]*\nSummary: "
  LIBRARIES mlt::mlt)
foreach(order before after)
  foreach(plugin global_plugin dll_main_free_plugin)
    set(name ${plugin}_${order})
    set(libraries mlt::mlt ${plugin})
    if(order STREQUAL "before")
      set(libraries ${plugin} mlt::mlt)
    endif()
    add_last_thread_tests(${name}
      "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====\nmlt : warning MLT001: 40 bytes in 1 blocks [^\n]*\n    ${plugin}.dll[+]0x[^\n]*\nmlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n    scenario_last_thread_${name}.exe[+]0x[^\n]*\nSummary: "
      LIBRARIES ${libraries} FAIL_REGEX MLT007)
  endforeach()
  # Without symbols the release CRT's own blocks are listed too, each marked.
  foreach(plugin static_crt_plugin static_dll_main_free_plugin)
    set(name ${plugin}_${order})
    set(plugin_block "in 1 blocks [^\n]*\n    ${plugin}.dll[+]0x[^\n]*\n")
    set(exe_block "mlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n    scenario_last_thread_${name}.exe[+]0x[^\n]*\n")
    set(libraries mlt::mlt ${plugin})
    set(notice "")
    set(freed_block FAIL_REGEX "mlt : warning MLT001: 48 bytes ${plugin_block}")
    if(order STREQUAL "before")
      set(libraries ${plugin} mlt::mlt)
      # As in static_dll_starts_first, mlt only names a /MT DLL that detaches after it.
      starts_first_notice(notice ${plugin}.dll)
      set(freed_block "")
    endif()
    add_last_thread_tests(${name}
      "${notice}.*====\n(${exe_block}(.*\n)?mlt : warning MLT001: 40 bytes ${plugin_block}|(.*\n)?mlt : warning MLT001: 40 bytes ${plugin_block}${exe_block}).*Summary: "
      LIBRARIES ${libraries} ${freed_block})
  endforeach()
endforeach()
# mlt tracks and checks on such a thread as on any other, up to its last call.
add_library(last_thread_work_plugin SHARED last_thread_work_plugin.cpp)
target_link_libraries(last_thread_work_plugin PRIVATE mlt_compile_options)
keep_pdb(last_thread_work_plugin)
set(last_thread_work_regex "==== mlt: 5 leak groups, 5 blocks, 256 bytes ====\n")
foreach(size 72 64 56 40)
  string(APPEND last_thread_work_regex
    "mlt : warning MLT001: ${size} bytes in 1 blocks [^\n]*\n    last_thread_work_plugin.dll[+]0x[^\n]*\n")
endforeach()
foreach(order before after)
  set(target scenario_last_thread_work_${order})
  set(libraries mlt::mlt last_thread_work_plugin)
  if(order STREQUAL "before")
    set(libraries last_thread_work_plugin mlt::mlt)
  endif()
  add_executable(${target} last_thread_exit.cpp)
  target_link_libraries(${target} PRIVATE ${libraries} mlt_compile_options)
  target_compile_definitions(${target} PRIVATE USER_DLL)
  keep_pdb(${target})
  add_test(NAME component.last_thread_work_${order}
    COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:${target}> -Dexpected_exit_code=7
            "-Dexit_message=" -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
  set_tests_properties(component.last_thread_work_${order} PROPERTIES
    PASS_REGULAR_EXPRESSION "${last_thread_work_regex}mlt : warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nmlt : error MLT002: double free of ${address} [(]96 B, allocated at last_thread_work_plugin.dll[+]0x[^\n]*\n[^\n]*\nSummary: [^\n]* 1 errors\n"
    FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL")
endforeach()
add_test(NAME component.last_thread_in_hook
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_last_thread_exe>
          -Dscenario_argument=in_hook -Dexpected_exit_code=7
          "-Dexit_message=process ended without running atexit"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.last_thread_in_hook PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;MLT00[2-9]")
# Such a thread can also run beside others. Its blocks are not tracked, its frees are.
add_mlt_scenario(thread_without_locals SOURCES thread_without_locals.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}thread_without_locals.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks ")

# The wrapper scripts report a wrong exit code as a CMake Error, which must fail a test even when its
# output matches the pass regex. The slowest test without a limit of its own takes 31 seconds.
get_property(component_tests DIRECTORY PROPERTY TESTS)
foreach(test IN LISTS component_tests)
  set_property(TEST ${test} APPEND PROPERTY FAIL_REGULAR_EXPRESSION "CMake Error")
  get_property(has_timeout TEST ${test} PROPERTY TIMEOUT SET)
  if(NOT has_timeout)
    set_tests_properties(${test} PROPERTIES TIMEOUT 120)
  endif()
endforeach()
