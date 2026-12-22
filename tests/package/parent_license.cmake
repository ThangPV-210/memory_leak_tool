# CMake includes this right after examples/basic calls project().
include(GNUInstallDirs)
file(WRITE "${PROJECT_BINARY_DIR}/LICENSE" "parent license")
install(FILES "${PROJECT_BINARY_DIR}/LICENSE" DESTINATION ${CMAKE_INSTALL_DOCDIR})
