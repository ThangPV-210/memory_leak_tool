# Two DLLs that link no CRT. The Debug runtime checks need one, and only a directory can drop them.
string(REGEX REPLACE "/RTC[^ ]*" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
foreach(plugin no_crt_plugin indirect_crt_plugin)
  add_library(${plugin} SHARED ${plugin}.cpp)
  target_compile_options(${plugin} PRIVATE /GS-)
  target_link_libraries(${plugin} PRIVATE mlt_compile_options)
  target_link_options(${plugin} PRIVATE /ENTRY:plugin_entry /NODEFAULTLIB)
endforeach()
target_link_libraries(indirect_crt_plugin PRIVATE unload_plugin)
