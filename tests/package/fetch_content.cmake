include("${CMAKE_CURRENT_LIST_DIR}/helpers.cmake")
file(REMOVE_RECURSE "${work_dir}")

run_without_warnings("${CMAKE_COMMAND}" -S "${source_dir}/examples/basic" -B "${work_dir}"
  -G "${generator}" -A x64 -DBASIC_FETCH_MLT=ON)
run_without_warnings("${CMAKE_COMMAND}" --build "${work_dir}" --config ${config})
check_no_pdb_directory("${work_dir}/${config}/mlt.dll")
check_basic_report("${work_dir}/${config}/basic.exe")
file(GLOB_RECURSE watch_exe "${work_dir}/mlt_watch.exe")
check_basic_watch("${watch_exe}" "${work_dir}/${config}/basic.exe")

# With MLT_INSTALL the parent installs mlt too, and both keep their own LICENSE.
run_without_warnings("${CMAKE_COMMAND}" -S "${source_dir}/examples/basic" -B "${work_dir}"
  -DMLT_INSTALL=ON "-DCMAKE_PROJECT_mlt_basic_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/parent_license.cmake")
run_without_warnings("${CMAKE_COMMAND}" --build "${work_dir}" --config ${config})
set(prefix "${work_dir}/prefix")
run("${CMAKE_COMMAND}" --install "${work_dir}" --config ${config} --prefix "${prefix}")
file(READ "${source_dir}/LICENSE" mlt_license)
file(READ "${prefix}/share/doc/mlt/LICENSE" installed_mlt_license)
file(READ "${prefix}/share/doc/mlt_basic/LICENSE" installed_parent_license)
if(NOT installed_mlt_license STREQUAL mlt_license)
  message(FATAL_ERROR "the installed mlt LICENSE has changed")
endif()
if(NOT installed_parent_license STREQUAL "parent license")
  message(FATAL_ERROR "mlt replaced the parent's LICENSE")
endif()
