# Loads mlt.dll at runtime, so one process has malloc both without and with mlt.
add_executable(bench_alloc bench_alloc.cpp)
target_link_libraries(bench_alloc PRIVATE mlt_compile_options)
add_dependencies(bench_alloc mlt)
