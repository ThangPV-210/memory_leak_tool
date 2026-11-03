add_library(mlt_core STATIC version.cpp)
target_include_directories(mlt_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(mlt_core PRIVATE MLT_VERSION_STRING="${PROJECT_VERSION}")
target_compile_options(mlt_core PRIVATE /W4 /permissive-)
