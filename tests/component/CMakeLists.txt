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
target_include_directories(scenario_dynamic_unload PRIVATE ${PROJECT_SOURCE_DIR}/src)
# A pass regex makes CTest ignore the exit code, so a wrapper error must fail the test.
set_tests_properties(component.dynamic_unload PROPERTIES
  PASS_REGULAR_EXPRESSION "\nerror MLT003: mismatched free of 0x[0-9a-f]+ [(]24 B from new[^\n]*, freed with delete[[][]][)]\n"
  FAIL_REGULAR_EXPRESSION "CMake Error")
# A plugin loaded after mlt.dll is hooked too, and its leak keeps the name once it is unloaded.
add_test(NAME component.dynamic_unload_late
  COMMAND ${CMAKE_COMMAND} -Dscenario=$<TARGET_FILE:scenario_dynamic_unload> -Dscenario_argument=late
          "-Dexit_message=no exit hook in the exe"
          -P ${CMAKE_CURRENT_SOURCE_DIR}/run_scenario.cmake)
set(late_unload_report "[[]mlt[]] active: [^\n]*hooked 2 modules\n==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n40 bytes in 1 blocks [(]40 B each[)]\n    unload_plugin.dll[+]0x[0-9a-f]+ <- [^\n]*\nerror MLT003: mismatched free of 0x[0-9a-f]+ [(]24 B from new[^\n]*, freed with delete[[][]][)]\n")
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
  PASS_REGULAR_EXPRESSION "\n[[]mlt[]] could not hook [A-Za-z]:[^\n]*[\\/]unload_plugin[.]dll\n(.*\n)?[[]mlt[]] Windows does not let mlt patch NtTerminateProcess[;] the exit report can be lost\n[[]mlt[]] no exit hook in the exe[^\n]*\n[[]mlt[]] active: [^\n]*\n${mismatch_notice}===="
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

# Only the debug CRT calls back inside free; a free there is untracked like any other.
add_mlt_scenario(nested_crt_free SOURCES nested_crt_free.cpp CONFIGURATIONS Debug
  PASS_REGEX "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\nSummary: .*SCENARIO OK")

# The new handler calls exit() inside malloc; exe (64 B) and plugin (48 B) globals still free theirs.
add_mlt_scenario(new_handler_exit SOURCES new_handler_exit.cpp LIBRARIES global_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[(]s[)] to finish their destructors\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- new_handler_exit.cpp[(]28[)] main${location}new_handler_exit.cpp[(]30[)]: warning MLT001: 24 bytes in 1 blocks [(]24 B each[)]\n    new_handler_exit.cpp[(]30[)] main\nSummary: "
  FAIL_REGEX "48 bytes" "64 bytes in" "report has no symbols")

# lock_holder.h keeps one block in every registry shard, so it must pick shards as registry.cpp does.
set(registry_source ${PROJECT_SOURCE_DIR}/src/runtime/registry.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${registry_source})
file(READ ${registry_source} registry_code)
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
      PASS_REGULAR_EXPRESSION "^[[]mlt[]] a terminated thread holds an mlt lock[;] printing a snapshot [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: .*${location}orphan_lock_plugin.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks .*${location}orphan_lock_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: [^\n]*\nSCENARIO OK\n"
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
set(orphan_snapshot "^[[]mlt[]] a terminated thread holds an mlt lock[;] printing a snapshot .*\nSummary: [^\n]*\n")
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
  add_test(NAME component.${argument}_exit COMMAND scenario_orphan_lock_exit ${argument})
endforeach()
set_tests_properties(component.large_late_report_exit component.little_memory_exit PROPERTIES
  TIMEOUT 60 ENVIRONMENT "MLT_OPTIONS=max_groups=0"
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 4,098 leak groups, .*\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;snapshot;Summary: .*Summary: ")
# _exit takes a snapshot with every thread alive, but must not wait for a suspended one.
foreach(lock depot shard)
  add_test(NAME component.suspended_${lock}_lock_exit
    COMMAND scenario_orphan_lock_exit ${lock} _exit)
  set_tests_properties(component.suspended_${lock}_lock_exit PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "[[]mlt[]] exit report skipped: a terminated thread holds an mlt lock\n"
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
# Nothing hooks the exit of an /MT exe, so only there does the report still wait for the loader lock.
set(static_crt_report "[[]mlt[]] active: [^\n]*\nmlt : warning MLT005: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 40 bytes [(]incomplete[)] ====${location}slow_unload_plugin.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\n")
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
  PASS_REGEX "SCENARIO OK\n.*${clean_header}\nerror MLT002: double free of ${address} [(]48 B, allocated at scenario_error_fallback.exe[+]${address}[)]\n    scenario_error_fallback.exe[+]0x[^\n]*\nSummary: [^\n]* 1 errors")
# The plugin does not link mlt::new, so its new and delete must not look like mismatches.
add_library(boundary_plugin SHARED boundary_plugin.cpp)
target_link_libraries(boundary_plugin PRIVATE mlt_compile_options)
keep_pdb(boundary_plugin)
add_mlt_scenario(dll_boundary SOURCES dll_boundary.cpp LIBRARIES boundary_plugin mlt::new
  PASS_REGEX "hooked 2 modules\n${clean_header}\nSummary: [^\n]* 2 allocations\nSCENARIO OK"
  FAIL_REGEX "MLT00")

# Live blocks from calls mlt does not hook are freed as usual, without an error.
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
foreach(line 43 48)
  expect_error(aligned_header_regex aligned_header.cpp ${line}
    "MLT004: invalid free of ${address} [(]not a live heap block[)]")
endforeach()
expect_error(aligned_header_regex aligned_header.cpp 56
  "MLT003: mismatched free of ${address} [(]96 B from aligned new${array} at aligned_header.cpp[(]53[)], freed with aligned delete[)]")
add_mlt_scenario(aligned_header SOURCES aligned_header.cpp LIBRARIES mlt::new
  PASS_REGEX "${aligned_header_regex}\nSummary: [^\n]* 3 errors\n.*SCENARIO OK")
add_mlt_scenario(realloc_aligned SOURCES realloc_aligned.cpp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 48 bytes ====\n.*error MLT003: mismatched free of ${address} [(]247 B from _aligned_malloc at realloc_aligned.cpp[(]10[)], freed with realloc[)], 200 times\n.* 200 errors\n(crt: [^\n]*\n)?SCENARIO OK.*${clean_header}")
add_mlt_scenario(layer_version SOURCES layer_version.cpp
  PASS_REGEX "^[[]mlt[]] mlt_new.cpp and mlt.dll have different versions[;] [^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n.*SCENARIO OK"
  FAIL_REGEX "different versions.*different versions" "MLT00[2-9]")
target_include_directories(scenario_layer_version PRIVATE ${PROJECT_SOURCE_DIR}/src)

# mlt cannot hook a CRT inside the module, so every report must name it and say it is incomplete.
function(static_crt_warning out module)
  set(${out} "mlt : warning MLT005: [A-Za-z]:[^\n]*[\\/]${module} appears to link the C runtime statically [(]/MT or /MTd[)][;] mlt cannot see its malloc and free calls, so this report is incomplete\n" PARENT_SCOPE)
endfunction()
set(incomplete_header "==== mlt: 0 leak groups, 0 blocks, 0 bytes [(]incomplete[)] ====\n")
set(incomplete_summary "Summary: [^\n]*[;] incomplete: 1 modules not tracked\n")
static_crt_warning(warning scenario_static_crt_leak.exe)
add_mlt_scenario(static_crt_leak SOURCES single_leak.cpp STATIC_CRT
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 0 modules\n${warning}${incomplete_header}${incomplete_summary}(crt: 1 blocks, 32 bytes\n)?SCENARIO OK\n[[]mlt[]] active: [^\n]*\n${warning}${incomplete_header}${incomplete_summary}$")
static_crt_warning(warning scenario_static_crt_msbuild.exe)
add_mlt_scenario(static_crt_msbuild SOURCES single_leak.cpp STATIC_CRT
  ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGEX "^${warning}(crt: 1 blocks, 32 bytes\n)?SCENARIO OK\n${warning}$")
static_crt_warning(warning scenario_static_crt_fallback.exe)
add_mlt_scenario(static_crt_fallback SOURCES exit_fallback.cpp STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] process ended without running atexit[;][^\n]*\n[[]mlt[]] active: [^\n]*\n${warning}${incomplete_header}${incomplete_summary}$")

# A /MT exe with a /MD DLL: the DLL's leak is still reported, the exe's 24 B only cost a warning.
static_crt_warning(warning scenario_static_crt_exe_shared_dll.exe)
add_mlt_scenario(static_crt_exe_shared_dll SOURCES dll_global_exit.cpp LIBRARIES global_plugin
  STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*, hooked 1 modules\n${warning}==== mlt: 1 leak groups, 1 blocks, 40 bytes [(]incomplete[)] ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [(]40 B each[)]\n    global_plugin.cpp[(]19[)] plugin_leak_block <- dll_global_exit.cpp[(]9[)] main\n${incomplete_summary}$")
# The other way round, only the DLL is named.
add_library(static_crt_plugin SHARED global_plugin.cpp)
target_link_libraries(static_crt_plugin PRIVATE mlt_compile_options)
use_static_crt(static_crt_plugin)
static_crt_warning(warning static_crt_plugin.dll)
add_mlt_scenario(shared_crt_exe_static_dll SOURCES dll_global_exit.cpp LIBRARIES static_crt_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 1 modules\n${warning}==== mlt: 1 leak groups, 1 blocks, 24 bytes [(]incomplete[)] ====${location}dll_global_exit.cpp[(]10[)]: warning MLT001: 24 bytes [^\n]*\n[^\n]*\n${incomplete_summary}$")
# Another /MT DLL; the option makes an exe import it without calling it.
add_library(static_crt_leak_plugin SHARED static_crt_leak_plugin.cpp)
target_link_libraries(static_crt_leak_plugin PRIVATE mlt_compile_options)
target_link_options(static_crt_leak_plugin INTERFACE /INCLUDE:__imp_static_crt_leak)
use_static_crt(static_crt_leak_plugin)
static_crt_warning(leak_plugin_warning static_crt_leak_plugin.dll)
add_mlt_scenario(two_static_crt_dlls SOURCES dll_global_exit.cpp
  LIBRARIES static_crt_plugin static_crt_leak_plugin
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n(${warning}${leak_plugin_warning}|${leak_plugin_warning}${warning})==== mlt: 1 leak groups, 1 blocks, 24 bytes [(]incomplete[)] ====\n.*[;] incomplete: 2 modules not tracked\n$")
# Only the debug CRT prints the snapshot for a stuck thread; see stuck_thread_exit.
add_mlt_scenario(static_crt_snapshot SOURCES stuck_thread_exit.cpp
  LIBRARIES global_plugin static_crt_leak_plugin mlt_iat_patch CONFIGURATIONS Debug
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] a thread is still inside a CRT call after 1 second[;] printing a snapshot [^\n]*\n[[]mlt[]] active: [^\n]*\n${leak_plugin_warning}==== mlt: [^\n]* bytes [(]incomplete[)] ====\n.*${incomplete_summary}$")
target_include_directories(scenario_static_crt_snapshot PRIVATE ${PROJECT_SOURCE_DIR}/src)
set_tests_properties(component.static_crt_snapshot PROPERTIES TIMEOUT 30)

# With mlt::new the exe's new and delete are tracked, but its malloc still is not.
static_crt_warning(warning scenario_static_crt_new_layer.exe)
add_mlt_scenario(static_crt_new_layer SOURCES global_ctor_leak.cpp LIBRARIES mlt::new STATIC_CRT
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*, hooked 0 modules\n${warning}==== mlt: 1 leak groups, 1 blocks, 72 bytes [(]incomplete[)] ====${location}global_ctor_leak.cpp[(](6|9)[)]: warning MLT001: 72 bytes [^\n]*\n[^\n]*\n${incomplete_summary}$")

# Blocks from a /MD DLL are released in a /MT module, a DLL first and then the exe itself.
# The /MT module's own HeapAlloc blocks, and those of its CRT, stay unlisted.
add_library(heap_owner_plugin SHARED heap_owner_plugin.cpp)
target_link_libraries(heap_owner_plugin PRIVATE mlt_compile_options)
keep_pdb(heap_owner_plugin)
add_library(static_crt_release_plugin SHARED static_crt_release.cpp)
target_link_libraries(static_crt_release_plugin PRIVATE mlt_compile_options)
keep_pdb(static_crt_release_plugin)
use_static_crt(static_crt_release_plugin)
set(resized_leak "==== mlt: 1 leak groups, 1 blocks, 300,000 bytes [(]incomplete[)] ====${location}static_crt_release.cpp[(]12[)]: warning MLT001: 300,000 bytes in 1 blocks [^\n]*\n[^\n]*\n${incomplete_summary}SCENARIO OK\n")
static_crt_warning(warning static_crt_release_plugin.dll)
add_mlt_scenario(static_crt_dll_release SOURCES static_crt_release_main.cpp
  LIBRARIES static_crt_release_plugin heap_owner_plugin
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 2 modules\n${warning}${resized_leak}")
static_crt_warning(warning scenario_static_crt_exe_release.exe)
add_mlt_scenario(static_crt_exe_release SOURCES static_crt_release_main.cpp static_crt_release.cpp
  LIBRARIES heap_owner_plugin STATIC_CRT
  PASS_REGEX "^[[]mlt[]] active: [^\n]*, hooked 1 modules\n${warning}${resized_leak}")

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
  add_test(NAME ${test_name} COMMAND scenario_shared_crt_kinds)
  set_tests_properties(${test_name} PROPERTIES
    ENVIRONMENT "MLT_OPTIONS=hook_system_modules=${hook_system_modules}"
    PASS_REGULAR_EXPRESSION "SCENARIO OK\n.*==== mlt: [^\n]* bytes ====\n(.*\n)?Summary: [^\n]* allocations\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;MLT005;incomplete;could not hook")
endforeach()

# What reaches a debugger, with stderr thrown away as in a GUI program.
add_executable(debugger_output debugger_output.cpp)
target_link_libraries(debugger_output PRIVATE mlt_compile_options)
function(add_debugger_test name target options pass_regex)
  add_test(NAME component.${name} COMMAND debugger_output $<TARGET_FILE:${target}>)
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 60
    ENVIRONMENT "MLT_OPTIONS=${options}"
    PASS_REGULAR_EXPRESSION "${pass_regex}"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;${ARGN}")
endfunction()
static_crt_warning(warning scenario_static_crt_leak.exe)
add_debugger_test(static_crt_debugger scenario_static_crt_leak "report=text"
  "${warning}${incomplete_header}${incomplete_summary}.*program exited with 0\n")
add_debugger_test(static_crt_msbuild_debugger scenario_static_crt_leak "report=msbuild"
  "${warning}.*program exited with 0\n" "====")
add_debugger_test(shared_crt_debugger scenario_single_leak "report=text"
  "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====\n.*program exited with 0\n" MLT005 incomplete)
add_debugger_test(not_hooked_debugger scenario_acg_skip "debugger_output=1"
  "[[]mlt[]] could not hook [A-Za-z]:[^\n]*[\\/]unload_plugin[.]dll\n.*program exited with 0\n"
  "could not hook.*could not hook")
add_debugger_test(not_hooked_debugger_off scenario_acg_skip "debugger_output=0"
  "program exited with 0\n" "[[]mlt[]]")

# DLLs loaded while the program runs are hooked before any of their code runs.
add_library(late_load_dependency SHARED late_load_dependency.cpp)
add_library(late_load_plugin SHARED late_load_plugin.cpp)
target_link_libraries(late_load_plugin PRIVATE late_load_dependency)
foreach(plugin late_load_dependency late_load_plugin)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  keep_pdb(${plugin})
endforeach()
add_mlt_scenario(late_load SOURCES late_load.cpp PASS_REGEX "==== mlt: 6 leak groups, 6 blocks, 621 bytes ====${location}late_load_dependency.cpp[(]14[)]: warning MLT001: 106 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_dependency.cpp[(](8|10)[)]: warning MLT001: 105 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]20[)]: warning MLT001: 104 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]19[)]: warning MLT001: 103 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(]28[)]: warning MLT001: 102 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_plugin.cpp[(](12|14)[)]: warning MLT001: 101 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
add_dependencies(scenario_late_load late_load_plugin)

# The final report names the source line of each version, though both had one path and address.
foreach(version first second)
  add_library(${version}_version_plugin SHARED replaced_plugin.cpp)
  target_link_libraries(${version}_version_plugin PRIVATE mlt_compile_options)
  target_link_options(${version}_version_plugin PRIVATE /BASE:0x7ff610000000 /DYNAMICBASE:NO)
  keep_pdb(${version}_version_plugin)
endforeach()
target_compile_definitions(second_version_plugin PRIVATE SECOND_VERSION)
add_mlt_scenario(replaced_dll SOURCES replaced_dll.cpp PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}replaced_plugin.cpp[(]14[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]14[)] [^\n]*leak_in_first <- [^\n]*\nSummary: .*SCENARIO OK\n.*==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}replaced_plugin.cpp[(]8[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]8[)] [^\n]*leak_in_second <- [^\n]*${location}replaced_plugin.cpp[(]14[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n    replaced_plugin.cpp[(]14[)] [^\n]*leak_in_first <- [^\n]*\nSummary: ")
add_dependencies(scenario_replaced_dll first_version_plugin second_version_plugin)

# A DLL with one heap import that mlt does not know is skipped whole.
add_library(foreign_free_plugin SHARED foreign_free_plugin.cpp)
target_link_libraries(foreign_free_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(foreign_free SOURCES foreign_free.cpp LIBRARIES foreign_free_plugin
  PASS_REGEX "[[]mlt[]] could not hook [^\n]*foreign_free_plugin[.]dll\n[[]mlt[]] active: [^\n]*hooked 1 modules\n[[]mlt[]] MLT003 is partly off: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n.*SCENARIO OK"
  FAIL_REGEX "48 bytes" "could not hook.*could not hook")

# The line printed at once names the DLL that made the mistake, not the one that was there before.
set(replaced_error_regex "MLT002[^\n]* at first_version_plugin[.]dll[+]0x[^\n]*\n[[]mlt[]] MLT002[^\n]* at second_version_plugin[.]dll[+]0x[^\n]*\nSCENARIO OK\n.*Summary: [^\n]* 2 errors")
add_mlt_scenario(replaced_dll_error SOURCES replaced_dll_error.cpp
  PASS_REGEX "${replaced_error_regex}")
add_dependencies(scenario_replaced_dll_error first_version_plugin second_version_plugin)
add_test(NAME component.replaced_dll_error_no_stack COMMAND scenario_replaced_dll_error)
set_tests_properties(component.replaced_dll_error_no_stack PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=stack_depth=0"
  PASS_REGULAR_EXPRESSION "${replaced_error_regex}" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")

# DLLs replace each other while a report reads the first symbol. The exe keeps its source lines, a
# line tells why the plugin has none, and the next report has them all. A report for MSBuild has no
# line below a leak.
set(swap_notice "[[]mlt[]] DLLs replaced each other while mlt read symbols, so some frames have no file[(]line[)]\n")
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
add_mlt_scenario(swap_in_report SOURCES swap_in_report.cpp PASS_REGEX "${swap_reports_text}"
  FAIL_REGEX "swapped.*DLLs replaced each other")
add_dependencies(scenario_swap_in_report first_version_plugin second_version_plugin)
add_test(NAME component.swap_in_report_msbuild COMMAND scenario_swap_in_report)
set_tests_properties(component.swap_in_report_msbuild PROPERTIES
  ENVIRONMENT "MLT_OPTIONS=report=msbuild" PASS_REGULAR_EXPRESSION "${swap_reports_msbuild}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;swapped.*DLLs replaced each other")

# Threads load and unload DLLs while reports run.
add_mlt_scenario(late_load_loop SOURCES late_load_loop.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 32 bytes ====${location}late_load_loop.cpp[(][0-9]+[)]: warning MLT001: 32 bytes in 1 blocks ")
add_dependencies(scenario_late_load_loop first_version_plugin second_version_plugin)
set_tests_properties(component.late_load_loop PROPERTIES TIMEOUT 60)

# The exit report waits for the destructors of a late DLL, unless it is gone by then. Such a DLL
# detaches before mlt.dll, so no notice says that the report waits.
set(late_global_regex "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_global_exit.cpp[(]27[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: ")
add_mlt_scenario(late_global_exit SOURCES late_global_exit.cpp
  PASS_REGEX "${late_global_regex}"
  FAIL_REGEX "48 bytes" "report has no symbols")
add_dependencies(scenario_late_global_exit global_plugin)
add_test(NAME component.late_global_exit_call COMMAND scenario_late_global_exit exit)
set_tests_properties(component.late_global_exit_call PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_global_regex}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;48 bytes;report has no symbols")
add_test(NAME component.late_global_unloaded COMMAND scenario_late_global_exit unload)
set_tests_properties(component.late_global_unloaded PROPERTIES
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}late_global_exit.cpp[(][0-9]+[)]: warning MLT001: 40 bytes in 1 blocks [^\n]*\n    global_plugin.dll[+]0x[0-9a-f]+ <- late_global_exit.cpp[(][^\n]*${location}late_global_exit.cpp[(]27[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: "
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;48 bytes;waits for;report has no symbols")

# The release CRT comes with a DLL of a debug program here, and the other way round.
add_library(other_crt_plugin SHARED late_load_dependency.cpp)
target_link_libraries(other_crt_plugin PRIVATE mlt_compile_options)
keep_pdb(other_crt_plugin)
set_target_properties(other_crt_plugin PROPERTIES
  MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<NOT:$<CONFIG:Debug>>:Debug>DLL")
static_crt_warning(warning static_crt_leak_plugin.dll)
add_mlt_scenario(late_kinds SOURCES late_kinds.cpp PASS_REGEX "${warning}==== mlt: 2 leak groups, 2 blocks, 211 bytes [(]incomplete[)] ====${location}late_load_dependency.cpp[(]14[)]: warning MLT001: 106 bytes in 1 blocks [^\n]*\n[^\n]*${location}late_load_dependency.cpp[(](8|10)[)]: warning MLT001: 105 bytes in 1 blocks [^\n]*\n[^\n]*\n${incomplete_summary}SCENARIO OK")
add_dependencies(scenario_late_kinds other_crt_plugin static_crt_leak_plugin)

# Functions that the program looks up itself, by name, by ordinal or through the delay-load helper.
add_mlt_scenario(looked_up_functions SOURCES looked_up_functions.cpp PASS_REGEX "==== mlt: 3 leak groups, 3 blocks, 216 bytes ====${location}looked_up_functions.cpp[(]56[)]: warning MLT001: 73 bytes in 1 blocks [^\n]*\n[^\n]*${location}looked_up_functions.cpp[(]55[)]: warning MLT001: 72 bytes in 1 blocks [^\n]*\n[^\n]*${location}looked_up_functions.cpp[(]54[)]: warning MLT001: 71 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
add_mlt_scenario(delay_load_heap SOURCES delay_load_heap.cpp LIBRARIES OneCore_apiset.lib delayimp
  PASS_REGEX "==== mlt: 1 leak groups, 1 blocks, 81 bytes ====${location}delay_load_heap.cpp[(]8[)]: warning MLT001: 81 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
target_link_options(scenario_delay_load_heap PRIVATE /DELAYLOAD:api-ms-win-core-heap-l1-1-0.dll)

# Once two layer versions are seen, only pairs of new and delete are certain among plain blocks.
add_mlt_scenario(mixed_layers SOURCES mixed_layers.cpp LIBRARIES mlt::new
  PASS_REGEX "${clean_header}\n[^\n]*mixed_layers.cpp[(][0-9]+[)]: error MLT003: mismatched free of ${address} [(]4 B from new at mixed_layers.cpp[(][0-9]+[)], freed with delete${array}[)]\n[^\n]*\nSummary: [^\n]* 1 errors\nSCENARIO OK")
target_include_directories(scenario_mixed_layers PRIVATE ${PROJECT_SOURCE_DIR}/src)

# A DLL without hooks frees tracked blocks and reuses their addresses; only certain errors are left.
# The leak is the false one the README warns about: the array whose address goes to no other start.
add_library(late_plugin SHARED late_plugin.cpp)
target_link_libraries(late_plugin PRIVATE mlt_compile_options)
keep_pdb(late_plugin)
set(certain_errors "active: [^\n]*\n${mismatch_notice}==== mlt: 1 leak groups, 1 blocks, 96 bytes ====\n.*error MLT003: mismatched free of ${address} [(]20 B from new${array}[^\n]*, freed with delete[)]\n.*error MLT003: mismatched free of ${address} [(]48 B from _aligned_malloc[^\n]*, freed with free[)]\n.*error MLT002: double free of .*error MLT004: invalid free of [^\n]*\n[^\n]*\nSummary: [^\n]* 4 errors\nSCENARIO OK")
# With hooks in the DLL every free is seen, so the leaks are the five of the DLL itself and the last
# mismatch is certain too.
set(late_dll_header "hooked 2 modules\n==== mlt: 5 leak groups, 5 blocks, 280 bytes ====")
set(late_dll_leaks "")
set(late_dll_unloaded_leaks "")
foreach(line 116 118 120 122 125)
  set(late_dll_callers " <- late_dll.cpp[(]64[)][^\n]* <- late_dll.cpp[(]${line}[)] main")
  string(APPEND late_dll_leaks "${location}late_plugin.cpp[(]20[)]: warning MLT001: 56 bytes in 1 blocks [^\n]*\n    late_plugin.cpp[(]20[)] late_leak${late_dll_callers}")
  string(APPEND late_dll_unloaded_leaks "${location}late_dll.cpp[(]64[)]: warning MLT001: 56 bytes in 1 blocks [^\n]*\n    late_plugin.dll[+]0x[0-9a-f]+${late_dll_callers}")
endforeach()
set(late_dll_errors "${location}late_dll.cpp[(]131[)]: error MLT003: mismatched free of ${address} [(]20 B from new${array} at late_dll.cpp[(]130[)], freed with delete[)]\n[^\n]*${location}late_dll.cpp[(]134[)]: error MLT003: mismatched free of ${address} [(]48 B from _aligned_malloc at late_dll.cpp[(]133[)], freed with free[)]\n[^\n]*${location}late_dll.cpp[(]137[)]: error MLT002: double free of ${address} [(]48 B, allocated at late_dll.cpp[(]135[)][)]\n[^\n]*${location}late_dll.cpp[(]140[)]: error MLT004: invalid free of [^\n]*\n[^\n]*${location}late_dll.cpp[(]142[)]: error MLT003: mismatched free of ${address} [(]52 B from new at late_dll.cpp[(]141[)], freed with free[)]\n[^\n]*\nSummary: [^\n]* 5 errors\nSCENARIO OK")
add_mlt_scenario(late_dll SOURCES late_dll.cpp LIBRARIES mlt_iat_patch mlt::new
  PASS_REGEX "${late_dll_header}${late_dll_leaks}${late_dll_errors}")
target_include_directories(scenario_late_dll PRIVATE ${PROJECT_SOURCE_DIR}/src)
add_dependencies(scenario_late_dll late_plugin)
add_test(NAME component.late_dll_unloaded COMMAND scenario_late_dll unload)
set_tests_properties(component.late_dll_unloaded PROPERTIES
  PASS_REGULAR_EXPRESSION "${late_dll_header}${late_dll_unloaded_leaks}${late_dll_errors}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_test(NAME component.unhooked_dll COMMAND scenario_late_dll unhooked)
add_test(NAME component.unhooked_dll_unloaded COMMAND scenario_late_dll unhooked unload)
# Without stacks the DLL must still be noticed.
add_test(NAME component.unhooked_dll_no_stack COMMAND scenario_late_dll unhooked)
set_tests_properties(component.unhooked_dll_no_stack PROPERTIES ENVIRONMENT "MLT_OPTIONS=stack_depth=0")
set_tests_properties(component.unhooked_dll component.unhooked_dll_unloaded
  component.unhooked_dll_no_stack PROPERTIES
  PASS_REGULAR_EXPRESSION "${certain_errors}"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
# The notice is not a diagnostic, but msbuild reports need it as well.
add_test(NAME component.unhooked_dll_msbuild COMMAND scenario_late_dll unhooked)
set_tests_properties(component.unhooked_dll_msbuild PROPERTIES ENVIRONMENT "MLT_OPTIONS=report=msbuild"
  PASS_REGULAR_EXPRESSION "\n${mismatch_notice}[A-Za-z]:[^\n]*: warning MLT001: .*SCENARIO OK\n${mismatch_notice}[A-Za-z]:"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;====")
# The snapshot of a debug build and the late report of a release build carry the notice too.
add_test(NAME component.stuck_late_dll COMMAND scenario_stuck_thread_exit late_dll)
add_dependencies(scenario_stuck_thread_exit late_plugin)
target_include_directories(scenario_stuck_thread_exit PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(scenario_stuck_thread_exit PRIVATE mlt_iat_patch)
set_tests_properties(component.stuck_late_dll PROPERTIES TIMEOUT 30
  PASS_REGULAR_EXPRESSION "SCENARIO OK\n[[]mlt[]] $<IF:${is_debug},a thread is still inside a CRT call after 1 second[;] printing a snapshot,exit report waits for 1 DLL>[^\n]*\n[[]mlt[]] active: [^\n]*\n${mismatch_notice}==== mlt: 0 leak groups"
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
add_test(NAME component.heap_destroy_system COMMAND scenario_heap_destroy)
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
add_mlt_scenario(heap_wrong_heap SOURCES heap_wrong_heap.cpp
  PASS_REGEX "${wrong_heap_regex}\nSummary: [^\n]* 7 errors\nSCENARIO OK")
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
  PASS_REGEX "==== mlt: 2 leak groups, 2 blocks, 3,579 bytes ====\n.*heap_once.cpp[(]13[)] main\n.*heap_once.cpp[(]12[)] main\n.*SCENARIO OK")
# With Windows modules hooked too, malloc reaches the hooks of ucrtbase's own HeapAlloc import.
add_test(NAME component.heap_once_system COMMAND scenario_heap_once)
set_tests_properties(component.heap_once_system PROPERTIES TIMEOUT 60
  ENVIRONMENT "MLT_OPTIONS=hook_system_modules=1:max_groups=0"
  PASS_REGULAR_EXPRESSION "heap_once.cpp[(]13[)]: warning MLT001: 2,345 bytes in 1 blocks .*heap_once.cpp[(]12[)]: warning MLT001: 1,234 bytes in 1 blocks .*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;could not hook;error MLT;heap_once.cpp[(]1[79][)];1,234 bytes[^=]*1,234 bytes")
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
add_test(NAME component.heap_destroy_raise_dead COMMAND scenario_heap_destroy_raise dead)
set_tests_properties(component.heap_destroy_raise_dead PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n.*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_test(NAME component.heap_destroy_raise_unseen COMMAND scenario_heap_destroy_raise unseen)
set_tests_properties(component.heap_destroy_raise_unseen PROPERTIES
  PASS_REGULAR_EXPRESSION "==== mlt: 2 leak groups, 2 blocks, 72 bytes ====\n.*SCENARIO OK"
  FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
add_test(NAME component.heap_destroy_raise_windows_dll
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
set(loader_lock_raw_report "[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 40 bytes ====\n40 bytes in 1 blocks [(]40 B each[)]\n    scenario_loader_lock_exit.exe[+]0x[^\n]*\nSummary: [^\n]*\n")
set(late_dll_notice "[[]mlt[]] exit report does not wait for 1 DLL[(]s[)] loaded at run time, so blocks their destructors free may be listed\n")
add_mlt_scenario(loader_lock_exit SOURCES loader_lock_exit.cpp
  PASS_REGEX "^SCENARIO OK\n([[]mlt[]] exit report waits for 1 DLL[^\n]*\n)?${loader_lock_exit_report}$")
# Every way to exit, with a plugin that the report waits for and with one it does not wait for.
function(add_loader_lock_test name modes report)
  add_test(NAME component.${name} COMMAND scenario_loader_lock_exit ${modes})
  set_tests_properties(component.${name} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^${report}$" FAIL_REGULAR_EXPRESSION "SCENARIO FAIL")
endfunction()
add_loader_lock_test(loader_lock_exit_unawaited unawaited "${loader_lock_exit_report}SCENARIO OK\n")
# CRT frames below exit do not mean that the CRT holds its exit lock.
add_loader_lock_test(exit_in_crt_callback crt_callbacks
  "SCENARIO OK\n([[]mlt[]] exit report waits for 1 DLL[^\n]*\n)?${loader_lock_exit_report}")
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
  add_test(NAME component.exit_handlers_${way} COMMAND scenario_exit_handlers ${way})
  set_tests_properties(component.exit_handlers_${way} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n${exit_handlers_notice_${way}}[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====\n24 bytes in 1 blocks [^\n]*\n    scenario_exit_handlers.exe[+]0x[^\n]*\nSummary: [^\n]*\n$")
endforeach()
add_mlt_scenario(unload_loop_exit SOURCES unload_loop_exit.cpp
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: .*${location}unload_loop_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: ")
add_mlt_scenario(dll_main_alloc_exit SOURCES dll_main_alloc_exit.cpp
  PASS_REGEX "SCENARIO OK\n.*${location}dll_main_alloc_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks .*\nSummary: .*\nSummary: ")
add_mlt_scenario(dll_main_exit SOURCES dll_main_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] exit was called from DllMain during mlt_report${no_symbols_end}[[]mlt[]] active: .*\n24 bytes in 1 blocks [(]24 B each[)]\n    scenario_dll_main_exit.exe[+]0x.*\nSummary: ")
add_mlt_scenario(double_exit SOURCES double_exit.cpp
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: [^\n]*\n==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}double_exit.cpp[(][0-9]+[)]: warning MLT001: [^\n]*\n[^\n]*\nSummary: [^\n]*\n$")
# Windows can fail to list the modules while another thread loads a DLL, so mlt tries 20 times.
# Out of tries, the report says why it has no file(line), and the next one has it again.
set(module_list_leak "==== mlt: 1 leak groups, 1 blocks, 24 bytes ====${location}module_list_error.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\n")
add_executable(scenario_module_list_error module_list_error.cpp)
target_link_libraries(scenario_module_list_error PRIVATE mlt::mlt mlt_compile_options)
keep_pdb(scenario_module_list_error)
foreach(failures 19 20)
  add_test(NAME component.module_list_error_${failures}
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
expect_error(msvcp_free_regex msvcp_free.cpp 38
  "MLT003: mismatched free of ${address} [(]24 B from new${array} at msvcp_free.cpp[(]37[)], freed with free[)]")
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
# mlt cannot write to the imports of this one, so it says so and judges no mismatch any more.
add_library(locked_windows_plugin SHARED windows_plugin.cpp)
target_compile_definitions(locked_windows_plugin PRIVATE LOCKED_IMPORTS)
target_link_libraries(locked_windows_plugin PRIVATE mlt_compile_options)
add_mlt_scenario(windows_dll_locked SOURCES windows_dll_locked.cpp
  LIBRARIES locked_windows_plugin mlt::new
  PASS_REGEX "[[]mlt[]] could not hook [^\n]*System32.windows_plugin[.]dll\n(.*\n)?SCENARIO OK\n(.*\n)?[[]mlt[]] MLT003 is partly off: "
  FAIL_REGEX "MLT00[2-9]: " "could not hook.*could not hook")
# The threads inside the DLL run on past the exit gate, and cost neither time nor a false MLT003.
add_mlt_scenario(windows_dll_exit SOURCES windows_dll_exit.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] exit report waits for 1 DLL[^\n]*\n[[]mlt[]] active: [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 64 bytes ====${location}global_plugin.cpp[(]19[)]: warning MLT001: 40 bytes in 1 blocks .*${location}windows_dll_exit.cpp[(]85[)]: warning MLT001: 24 bytes in 1 blocks "
  FAIL_REGEX "MLT00[2-9]" "printing a snapshot" "exit report skipped")
set_tests_properties(component.windows_dll_exit PROPERTIES TIMEOUT 60)
# Another thread reuses the address of a destroyed heap before mlt drops its records.
add_mlt_scenario(windows_dll_destroy SOURCES windows_dll_destroy.cpp LIBRARIES windows_plugin
  PASS_REGEX "==== mlt: 1 leak groups, 2 blocks, 130 bytes ====${location}windows_dll_destroy.cpp[(]24[)]: warning MLT001: 130 bytes in 2 blocks [^\n]*\n[^\n]*\nSummary: [^\n]*\nSCENARIO OK")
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
foreach(entry "49;300,001" "41;300,000" "0;200,000" "147;51" "43;46" "42;45")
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
  PASS_REGEX "${late_header}3 leak groups, 17 blocks, 3,000,112 bytes ====${location}windows_dll_late_full.cpp[(]58[)]: warning MLT001: 3,000,000 bytes in 15 blocks [^\n]*\n[^\n]*${location}windows_dll_late_full.cpp[(]56[)]: warning MLT001: 72 bytes in 1 blocks [^\n]*\n[^\n]*${plugin_leak}[[]mlt[]] other threads freed more than 65,536 blocks while the process was exiting[;] some leaks listed here may be false\nSummary: "
  FAIL_REGEX ${late_errors})
set_tests_properties(component.windows_dll_late_full PROPERTIES TIMEOUT 60)
# A thread is suspended while it holds the lock of the log: the exiting thread goes on without it.
set(late_lock_notice "[[]mlt[]] a stopped thread held an mlt lock, so mlt missed some frees while the process was exiting[;] some leaks listed here may be false\n")
add_mlt_scenario(windows_dll_late_lock SOURCES windows_dll_late_lock.cpp
  LIBRARIES windows_plugin global_plugin mlt::new
  PASS_REGEX "SCENARIO OK\n[[]mlt[]] active: .*${late_lock_notice}Summary: .*[[]mlt[]] a terminated thread holds an mlt lock[;] printing a snapshot "
  FAIL_REGEX "exit report skipped" "MLT00[2-9]: ")
use_lock_holder(scenario_windows_dll_late_lock)
# The same thread runs on afterwards, but its old entries no longer touch the records.
add_test(NAME component.windows_dll_late_lock_resumed COMMAND scenario_windows_dll_late_lock resume)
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
  add_test(NAME component.windows_dll_end_${end}
    COMMAND scenario_windows_dll_end_no_object ${end})
  set_tests_properties(component.windows_dll_end_${end} PROPERTIES TIMEOUT 60
    PASS_REGULAR_EXPRESSION "^SCENARIO OK\n[[]mlt[]] no exit hook in the exe[;] report has no symbols\n[[]mlt[]] active: .*24 bytes in 1 blocks "
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;printing a snapshot;exit report skipped;provisional")
endforeach()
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
set(static_crt_leaks "mlt : warning MLT005: [^\n]*scenario_trapped_exit_static_crt.exe appears to link [^\n]*\n==== mlt: 2 leak groups, 2 blocks, 88 bytes [(]incomplete[)] ====")
set(with_symbols "${location}${plugin_file}48 bytes in 1 blocks ")
set(without_symbols "\n48 bytes in 1 blocks [(]48 B each[)]\n    lock_waiting_plugin.dll[+]0x")
set(no_atexit_notice "[[]mlt[]] process ended without running atexit[;] report has no symbols\n")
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
add_trapped_exit_test(late_dll_exit trapped_exit "exit$<SEMICOLON>late_dll"
  "${waits_notice}" "${three_leaks}${with_symbols}")
foreach(end _exit _Exit quick_exit ExitProcess RtlExitUserProcess)
  add_trapped_exit_test(looked_up_${end} trapped_exit "${end}$<SEMICOLON>looked_up"
    "${no_atexit_notice}${waits_notice}" "${three_leaks}${without_symbols}")
endforeach()
foreach(end _exit _Exit quick_exit ExitProcess)
  add_trapped_exit_test(late_dll_${end} trapped_exit "${end}$<SEMICOLON>late_dll"
    "${no_atexit_notice}${waits_notice}" "${three_leaks}${without_symbols}")
endforeach()
foreach(end return exit)
  add_trapped_exit_test(static_crt_${end} trapped_exit_static_crt ${end}
    "${waits_notice}" "${static_crt_leaks}${with_symbols}")
endforeach()
foreach(end _exit _Exit quick_exit ExitProcess plugin)
  add_trapped_exit_test(static_crt_${end} trapped_exit_static_crt ${end}
    "${no_atexit_notice}${waits_notice}" "${static_crt_leaks}${without_symbols}")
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
add_test(NAME component.trapped_debugger
  COMMAND debugger_output $<TARGET_FILE:scenario_trapped_exit> return)
add_test(NAME component.trapped_debugger_cut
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
  add_test(NAME component.late_detach_${end} COMMAND scenario_late_detach_exit ${end})
  set_tests_properties(component.late_detach_${end} PROPERTIES TIMEOUT 30
    PASS_REGULAR_EXPRESSION "\nSummary: [^\n]*\nlate plugin waits\n$"
    FAIL_REGULAR_EXPRESSION "SCENARIO FAIL;provisional;ended the process;Summary: .*Summary: ")
endforeach()
# Another thread ends the process while mlt prints the report line by line.
add_mlt_scenario(interrupted_exit SOURCES interrupted_exit.cpp
  ENVIRONMENT "MLT_OPTIONS=debugger_output=1"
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
  PASS_REGEX "^SCENARIO OK\n[[]mlt[]] active: .*${location}own_dbghelp_exit.cpp[(][0-9]+[)]: warning MLT001: 24 bytes in 1 blocks ")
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
