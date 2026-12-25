# Separate, so the tests can link it.
add_library(mlt_watch_core STATIC
  command_line.cpp
  growth_rule.cpp
  symbolizer.cpp
  watch_report.cpp
  watched_program.cpp)
target_include_directories(mlt_watch_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mlt_watch_core PUBLIC mlt_core dbghelp PRIVATE mlt_compile_options)

add_executable(mlt_watch main.cpp)
add_executable(mlt::mlt_watch ALIAS mlt_watch)
target_link_libraries(mlt_watch PRIVATE mlt_watch_core mlt_compile_options)
# The build machine's directory stays out of the exe, and dbghelp.dll comes from System32 only.
target_link_options(mlt_watch PRIVATE /PDBALTPATH:$<TARGET_PDB_FILE_NAME:mlt_watch>
  /DEPENDENTLOADFLAG:0x800)
