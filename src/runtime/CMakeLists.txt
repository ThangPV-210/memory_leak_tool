# Import table logic without the Win32 writes, so unit tests run it on a fake image.
add_library(mlt_iat_patch STATIC iat_patch.cpp module_identity.cpp static_crt.cpp)
target_include_directories(mlt_iat_patch PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_iat_patch PRIVATE mlt_compile_options)

# Separate, so unit tests can make its allocations fail.
add_library(mlt_loaded_modules STATIC loaded_modules.cpp)
target_include_directories(mlt_loaded_modules PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_loaded_modules PRIVATE mlt_compile_options)

# Separate, so unit tests can close the gate without ending the process.
add_library(mlt_exit_gate STATIC exit_gate.cpp)
target_include_directories(mlt_exit_gate PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_exit_gate PRIVATE mlt_compile_options)

# Kept out of the DLL sources so unit tests can link it.
add_library(mlt_report_snapshot STATIC report_snapshot.cpp)
target_include_directories(mlt_report_snapshot PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_report_snapshot PRIVATE mlt_compile_options)

# Separate, so unit tests compare it with CaptureStackBackTrace.
add_library(mlt_stack_walk STATIC stack_walk.cpp)
target_include_directories(mlt_stack_walk PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_stack_walk PRIVATE mlt_compile_options)

# Kept out of the DLL sources so unit tests can link them.
add_library(mlt_stub_patch STATIC stub_patch.cpp)
target_include_directories(mlt_stub_patch PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_stub_patch PRIVATE mlt_compile_options)
add_library(mlt_pipe_write STATIC pipe_write.cpp)
target_include_directories(mlt_pipe_write PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(mlt_pipe_write PRIVATE mlt_compile_options PUBLIC ntdll)

# Its own library, because the C++ flags, also those of a parent project, mean nothing to MASM.
add_library(mlt_exit_trap_asm OBJECT exit_trap_relay.asm)
set_target_properties(mlt_exit_trap_asm PROPERTIES COMPILE_OPTIONS "")

add_library(mlt SHARED
  api.cpp
  capture.cpp
  debug_output.cpp
  dll_main.cpp
  exit_trap.cpp
  heap_hooks.cpp
  heap_ids.cpp
  hooks_iat.cpp
  leak_lists.cpp
  modules.cpp
  new_layer.cpp
  record_drop.cpp
  registry.cpp
  release_check.cpp
  report.cpp
  static_modules.cpp
  symbols.cpp
  watch_collector.cpp)
add_library(mlt::mlt ALIAS mlt)
target_include_directories(mlt PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(mlt PRIVATE MLT_BUILDING_DLL)
target_link_libraries(mlt PRIVATE mlt_core mlt_exit_gate mlt_exit_trap_asm mlt_iat_patch
  mlt_loaded_modules mlt_pipe_write mlt_report_snapshot mlt_stack_walk mlt_stub_patch
  mlt_compile_options)
# Keeps the build machine's directory out of mlt.dll.
target_link_options(mlt PRIVATE /PDBALTPATH:$<TARGET_PDB_FILE_NAME:mlt>)

# Linked into every exe that uses mlt, so the report runs after the user's globals die.
add_library(mlt_lifetime STATIC lifetime.cpp)
target_link_libraries(mlt_lifetime PRIVATE mlt_compile_options)
target_link_libraries(mlt INTERFACE mlt_lifetime)
