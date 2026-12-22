# Configures a parent project that pulls mlt in with FetchContent; nothing is built or downloaded.
add_test(NAME package.subproject
  COMMAND ${CMAKE_COMMAND} --fresh -S ${CMAKE_CURRENT_SOURCE_DIR}/subproject
          -B ${CMAKE_CURRENT_BINARY_DIR}/subproject_$<CONFIG>
          -G ${CMAKE_GENERATOR} -A x64 -DFETCHCONTENT_SOURCE_DIR_MLT=${PROJECT_SOURCE_DIR})

# Installs the package, then builds and runs examples/basic against it.
add_test(NAME package.find_package
  COMMAND ${CMAKE_COMMAND} -Dsource_dir=${PROJECT_SOURCE_DIR} -Dbuild_dir=${PROJECT_BINARY_DIR}
          -Dwork_dir=${CMAKE_CURRENT_BINARY_DIR}/find_package_$<CONFIG> -Dconfig=$<CONFIG>
          -Dgenerator=${CMAKE_GENERATOR} -P ${CMAKE_CURRENT_SOURCE_DIR}/find_package.cmake)
