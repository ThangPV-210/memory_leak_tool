add_library(mlt SHARED
  api.cpp
  capture.cpp
  dll_main.cpp
  hooks_iat.cpp
  registry.cpp
  report.cpp
  symbols.cpp)
add_library(mlt::mlt ALIAS mlt)
target_include_directories(mlt PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(mlt PRIVATE MLT_BUILDING_DLL)
target_link_libraries(mlt PRIVATE mlt_core mlt_compile_options)

# Linked into every exe that uses mlt, so the report runs after the user's globals die.
add_library(mlt_lifetime STATIC lifetime.cpp)
target_link_libraries(mlt_lifetime PRIVATE mlt_compile_options)
target_link_libraries(mlt INTERFACE mlt_lifetime)
