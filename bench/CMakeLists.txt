# Loads mlt.dll at runtime, so one process has malloc both without and with mlt.
add_executable(bench_alloc bench_alloc.cpp)
target_link_libraries(bench_alloc PRIVATE mlt_compile_options)
add_dependencies(bench_alloc mlt)

# Builds the registry in, because mlt.dll does not export the scan.
add_executable(bench_scan bench_scan.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/heap_ids.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/record_drop.cpp
  ${PROJECT_SOURCE_DIR}/src/runtime/registry.cpp)
target_link_libraries(bench_scan PRIVATE mlt_core mlt_exit_gate mlt_compile_options)
