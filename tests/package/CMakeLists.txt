# Configures a parent project that pulls mlt in with FetchContent; nothing is built or downloaded.
add_test(NAME package.subproject
  COMMAND ${CMAKE_COMMAND} --fresh -S ${CMAKE_CURRENT_SOURCE_DIR}/subproject
          -B ${CMAKE_CURRENT_BINARY_DIR}/subproject_$<CONFIG>
          -G ${CMAKE_GENERATOR} -A x64 -DFETCHCONTENT_SOURCE_DIR_MLT=${PROJECT_SOURCE_DIR})
