# Tier 3: run by hand, not registered with CTest.
add_executable(mlt_manual manual_scenarios.cpp)
target_link_libraries(mlt_manual PRIVATE mlt::mlt mlt_compile_options)
