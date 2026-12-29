# Its own library, because the C++ warning flags mean nothing to the assembler.
add_library(mlt_unit_asm OBJECT frame_pointer_call.asm)

add_executable(mlt_unit_tests
  aggregator_test.cpp
  block_kind_test.cpp
  capture_test.cpp
  crt_owner_test.cpp
  error_log_test.cpp
  exit_gate_test.cpp
  formatter_test.cpp
  frame_size_cache_test.cpp
  freed_table_test.cpp
  growth_rule_test.cpp
  heap_table_test.cpp
  iat_patch_test.cpp
  late_drops_test.cpp
  library_code_test.cpp
  loaded_modules_test.cpp
  module_identity_test.cpp
  module_list_test.cpp
  option_parser_test.cpp
  pipe_write_test.cpp
  ptr_table_test.cpp
  registry_test.cpp
  report_snapshot_test.cpp
  shutdown_lock_test.cpp
  stack_depot_test.cpp
  stack_totals_test.cpp
  stack_walk_test.cpp
  static_crt_test.cpp
  static_modules_test.cpp
  stats_test.cpp
  stub_patch_test.cpp
  symbolizer_test.cpp
  version_test.cpp
  watch_command_line_test.cpp
  watch_frames_test.cpp
  watch_report_test.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/capture.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/heap_ids.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/modules.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/record_drop.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/registry.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/static_modules.cpp)
target_compile_definitions(mlt_unit_tests PRIVATE MLT_EXPECTED_VERSION="${PROJECT_VERSION}")
target_link_libraries(mlt_unit_tests PRIVATE mlt_unit_asm mlt_core mlt_exit_gate mlt_iat_patch
  mlt_loaded_modules mlt_pipe_write mlt_report_snapshot mlt_stack_walk mlt_stub_patch mlt_watch_core
  mlt_compile_options GTest::gtest_main shell32 ws2_32)

# Two DLLs that differ in one frame size and always load at the same address.
foreach(plugin small_frame_plugin large_frame_plugin)
  add_library(${plugin} SHARED reused_address_plugin.cpp)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  target_link_options(${plugin} PRIVATE /BASE:0x250000000 /DYNAMICBASE:NO /INCREMENTAL:NO
    $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
  add_dependencies(mlt_unit_tests ${plugin})
endforeach()
# symbolizer_test reads the PDBs of these in Release too.
foreach(target mlt_unit_tests small_frame_plugin)
  set_target_properties(${target} PROPERTIES
    MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
  target_link_options(${target} PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
endforeach()
add_dependencies(mlt_unit_tests mlt)
target_compile_definitions(small_frame_plugin PRIVATE FRAME_PADDING=256)
target_compile_definitions(large_frame_plugin PRIVATE FRAME_PADDING=1024)

gtest_discover_tests(mlt_unit_tests PROPERTIES TIMEOUT 60)
