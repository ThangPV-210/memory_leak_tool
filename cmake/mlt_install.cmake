include(CMakePackageConfigHelpers)
include(GNUInstallDirs)

# Later package targets join this list.
set(package_targets mlt mlt_lifetime mlt_watch)
set(package_dir ${CMAKE_INSTALL_LIBDIR}/cmake/mlt)

# Installed targets must not point back into the source tree.
set_target_properties(mlt PROPERTIES INTERFACE_INCLUDE_DIRECTORIES
  "$<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>")
set_target_properties(mlt_lifetime PROPERTIES INTERFACE_LINK_LIBRARIES "")

# The package ships mlt.pdb for Release too.
set_target_properties(mlt mlt_core mlt_iat_patch mlt_report_snapshot mlt_stack_walk PROPERTIES
  MSVC_DEBUG_INFORMATION_FORMAT "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
target_link_options(mlt PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>
  $<$<CONFIG:Release>:/OPT:ICF>)
# Without debug info the user's linker looks for no compile PDB (LNK4099).
set_target_properties(mlt_lifetime PROPERTIES MSVC_DEBUG_INFORMATION_FORMAT "")

# Debug and Release share one prefix, so each config gets its own directory.
install(TARGETS ${package_targets} EXPORT mltTargets
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}/$<CONFIG> COMPONENT mlt
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}/$<CONFIG> COMPONENT mlt
  INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES $<TARGET_PDB_FILE:mlt> DESTINATION ${CMAKE_INSTALL_BINDIR}/$<CONFIG>
  COMPONENT symbols OPTIONAL)
install(DIRECTORY ${PROJECT_SOURCE_DIR}/include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  COMPONENT mlt)
# A parent project may have set CMAKE_INSTALL_DOCDIR to its own directory.
install(FILES ${PROJECT_SOURCE_DIR}/LICENSE DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/mlt
  COMPONENT mlt)
install(EXPORT mltTargets NAMESPACE mlt:: DESTINATION ${package_dir} COMPONENT mlt)

configure_package_config_file(${CMAKE_CURRENT_LIST_DIR}/mltConfig.cmake.in
  ${PROJECT_BINARY_DIR}/mltConfig.cmake INSTALL_DESTINATION ${package_dir})
# 0.x minor releases may break the API; use SameMajorVersion from 1.0 on.
write_basic_package_version_file(${PROJECT_BINARY_DIR}/mltConfigVersion.cmake
  COMPATIBILITY SameMinorVersion)
install(FILES ${PROJECT_BINARY_DIR}/mltConfig.cmake ${PROJECT_BINARY_DIR}/mltConfigVersion.cmake
  DESTINATION ${package_dir} COMPONENT mlt)
