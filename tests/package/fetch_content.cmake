include("${CMAKE_CURRENT_LIST_DIR}/helpers.cmake")
file(REMOVE_RECURSE "${work_dir}")

run_without_warnings("${CMAKE_COMMAND}" -S "${source_dir}/examples/basic" -B "${work_dir}"
  -G "${generator}" -A x64 -DBASIC_FETCH_MLT=ON)
run_without_warnings("${CMAKE_COMMAND}" --build "${work_dir}" --config ${config})
check_no_pdb_directory("${work_dir}/${config}/mlt.dll")
check_basic_report("${work_dir}/${config}/basic.exe")
