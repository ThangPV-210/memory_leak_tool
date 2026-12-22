# Opt-in: compiles the operator new and delete replacements into the target that links it.
add_library(mlt_new INTERFACE)
add_library(mlt::new ALIAS mlt_new)
target_sources(mlt_new INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/mlt_new.cpp)
target_link_libraries(mlt_new INTERFACE mlt)
