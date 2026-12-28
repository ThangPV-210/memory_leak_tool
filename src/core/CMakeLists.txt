add_library(mlt_core STATIC
  aggregator.cpp
  block_kind.cpp
  crt_owner.cpp
  error_log.cpp
  formatter.cpp
  freed_table.cpp
  heap_table.cpp
  late_drops.cpp
  library_code.cpp
  module_list.cpp
  option_parser.cpp
  ptr_table.cpp
  raw_allocator.cpp
  stack_depot.cpp
  stack_totals.cpp
  stats.cpp
  version.cpp
  watch_reader.cpp
  watch_writer.cpp)
target_include_directories(mlt_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(mlt_core PRIVATE MLT_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(mlt_core PRIVATE mlt_compile_options)
