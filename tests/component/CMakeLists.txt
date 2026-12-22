# Release builds keep a PDB too, so reports resolve file(line) in both configs.
function(keep_pdb target)
  set_target_properties(${target} PROPERTIES
    MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
  target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
endfunction()

# Builds a scenario exe linked to mlt and passes when its output matches PASS_REGEX.
# Write [(] instead of \\( in regexes; \\( does not survive the trip into CTest.
# Write [;] for a semicolon; a plain one splits the regex and any one part then passes the test.
function(add_mlt_scenario name)
  cmake_parse_arguments(PARSE_ARGV 1 scenario "" "PASS_REGEX"
    "SOURCES;LIBRARIES;FAIL_REGEX;ENVIRONMENT;CONFIGURATIONS")
  set(target scenario_${name})
  add_executable(${target} ${scenario_SOURCES})
  # Init order follows the exe's import order (first reference), not the link line order.
  target_link_libraries(${target} PRIVATE ${scenario_LIBRARIES} mlt::mlt mlt_compile_options)
  keep_pdb(${target})

  set(fail_regex "SCENARIO FAIL")
  list(APPEND fail_regex ${scenario_FAIL_REGEX})
  if(scenario_CONFIGURATIONS)
    add_test(NAME component.${name} COMMAND ${target} CONFIGURATIONS ${scenario_CONFIGURATIONS})
  else()
    add_test(NAME component.${name} COMMAND ${target})
  endif()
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
add_mlt_scenario(msbuild_report SOURCES single_leak.cpp ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGEX "^[A-Za-z]:[^\n]*single_leak.cpp[(]5[)]: warning MLT001: 32 bytes in 1 blocks [(]32 B each[)]\n(crt: [^\n]*\n)?SCENARIO OK\n"
  FAIL_REGEX "====" "Summary:" "single_leak.cpp[(]5[)] main")
add_mlt_scenario(color_always SOURCES single_leak.cpp ENVIRONMENT "MLT_OPTIONS=color=1"
  PASS_REGEX "${escape}[[]1m==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${escape}[[]0m${location}single_leak.cpp[(]5[)]: ${escape}[[]33mwarning MLT001${escape}[[]0m: 32 bytes")
add_mlt_scenario(exit_report SOURCES exit_report.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}exit_report.cpp[(]13[)]: warning MLT001: 24 bytes in 1 blocks"
  FAIL_REGEX "report has no symbols")
add_mlt_scenario(exit_fallback SOURCES exit_fallback.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] process ended without running atexit[;] report has no symbols\n.*==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n24 bytes in 1 blocks [(]24 B each[)]\n    scenario_exit_fallback.exe[+]0x")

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

# Under ACG the plugin's executable IAT page cannot be patched, so mlt skips it and says so.
add_executable(scenario_acg_skip acg_skip.cpp)
target_link_libraries(scenario_acg_skip PRIVATE mlt_compile_options)
add_dependencies(scenario_acg_skip mlt unload_plugin)
add_test(NAME component.acg_skip
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_acg_skip>
          "-Dexit_message=no exit hook in the exe"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set_tests_properties(component.acg_skip PROPERTIES
  PASS_REGULAR_EXPRESSION "\n[[]mlt[]] could not hook [A-Za-z]:[^\n]*[\\/]unload_plugin[.]dll\n"
  FAIL_REGULAR_EXPRESSION "CMake Error")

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
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====\n40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.dll[+]0x[0-9a-f]+ <- scenario_dll_global_fallback.exe[+]0x[^\n]*\n24 bytes in 1 blocks [(]24 B each[)]\n    scenario_dll_global_fallback.exe[+]0x"
  FAIL_REGULAR_EXPRESSION "CMake Error;48 bytes")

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

# Only the debug CRT calls back inside free; a free there is not untracked, so the block stays listed.
add_mlt_scenario(nested_crt_free SOURCES nested_crt_free.cpp CONFIGURATIONS Debug
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====${location}nested_crt_free.cpp[(]26[)]: warning MLT001: 48 bytes in 1 blocks [(]48 B each[)]\n    nested_crt_free.cpp[(]26[)] main\n.*SCENARIO OK")

# The new handler calls exit() inside malloc; exe (64 B) and plugin (48 B) globals still free theirs.
add_mlt_scenario(new_handler_exit SOURCES new_handler_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[(]s[)] to finish their destructors\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- new_handler_exit.cpp[(]28[)] main${location}new_handler_exit.cpp[(]30[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    new_handler_exit.cpp[(]30[)] main\nSummary: "
  FAIL_REGEX "48 bytes" "64 bytes in" "report has no symbols")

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
  foreach(lock depot shard)
    set(test_name component.orphan_${lock}_lock_exit${suffix})
    add_test(NAME ${test_name}
      COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_orphan_lock_exit${suffix}>
              -Dscenario_argument=${lock}
              -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
    # A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 60
      PASS_REGULAR_EXPRESSION "^[[]mlt[]] a terminated thread holds an mlt lock[;] printing a snapshot [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: .*${location}orphan_lock_plugin.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks .*${location}orphan_lock_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: [^\n]*\nSCENARIO OK\n"
      FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;exit report skipped;exit report waits")
  endforeach()
endforeach()
target_compile_definitions(orphan_lock_plugin_mlt_import PRIVATE IMPORT_MLT)
target_link_libraries(orphan_lock_plugin_mlt_import PRIVATE mlt::mlt)
# A report over 1 MiB is cut in the snapshot, which must say so.
add_test(NAME component.large_snapshot_exit
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_orphan_lock_exit>
          -Dscenario_argument=large_report
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set_tests_properties(component.large_snapshot_exit PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_OPTIONS=max_groups=0"
  PASS_REGULAR_EXPRESSION "\n[[]mlt[]] snapshot cut at its size limit[;] lower max_groups to fit it\nSCENARIO OK\n"
  FAIL_REGULAR_EXPRESSION "CMake Error;SCENARIO FAIL;\nSummary: ")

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
add_test(NAME component.stuck_no_leak COMMAND scenario_stuck_thread_exit no_leak)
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
  PASS_REGEX "==== mlt: 1 leak groups, 1,000 blocks, 24,000 bytes ====${location}threads_leak.cpp[(]12[)]: warning MLT001: 24,000 bytes in 1,000 blocks [(]24 B each[)]\n    threads_leak.cpp[(]12[)] run_rounds[^\n]*\nSummary: 24,000 bytes leaked[^\n] peak about 2[34][.][0-9] KB [(]within 1[.]0 MB[)][^\n] 8,000,0[0-9][0-9] allocations\n.*SCENARIO OK")
