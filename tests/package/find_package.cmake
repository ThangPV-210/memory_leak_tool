file(REMOVE_RECURSE "${work_dir}")
set(prefix "${work_dir}/prefix")

function(run)
  execute_process(COMMAND ${ARGN} RESULT_VARIABLE exit_code OUTPUT_VARIABLE output
    ERROR_VARIABLE output)
  if(NOT exit_code STREQUAL "0")
    list(JOIN ARGN " " command)
    message(FATAL_ERROR "'${command}' exited with '${exit_code}'\n${output}")
  endif()
  set(run_output "${output}" PARENT_SCOPE)
endfunction()

# The PDB is a component of its own, so it can be left out.
run("${CMAKE_COMMAND}" --install "${build_dir}" --config ${config} --prefix "${prefix}"
  --component mlt)
file(GLOB_RECURSE pdb_files "${prefix}/*.pdb")
if(pdb_files)
  message(FATAL_ERROR "component mlt installs ${pdb_files}")
endif()
run("${CMAKE_COMMAND}" --install "${build_dir}" --config ${config} --prefix "${prefix}")
if(NOT EXISTS "${prefix}/bin/${config}/mlt.pdb")
  message(FATAL_ERROR "mlt.pdb was not installed")
endif()

# The package must keep working without the source and build trees.
# mlt_lifetime.lib is left out: cl always records the path of its .obj, which no tool reads back.
file(GLOB_RECURSE package_files "${prefix}/*.cmake" "${prefix}/*.h" "${prefix}/*.dll")
foreach(package_file IN LISTS package_files)
  file(STRINGS "${package_file}" lines)
  string(TOLOWER "${lines}" lines)
  string(REPLACE "\\" "/" lines "${lines}")
  foreach(tree IN ITEMS "${source_dir}" "${build_dir}")
    string(TOLOWER "${tree}" tree)
    string(FIND "${lines}" "${tree}" position)
    if(NOT position EQUAL -1)
      message(FATAL_ERROR "${package_file} contains ${tree}")
    endif()
  endforeach()
endforeach()

file(STRINGS "${prefix}/bin/${config}/mlt.dll" pdb_name REGEX "mlt.*[.]pdb")
if(NOT pdb_name STREQUAL "mlt.pdb")
  message(FATAL_ERROR "mlt.dll looks for its PDB at '${pdb_name}'")
endif()

# 1.x releases stay compatible with each other, but not with other major versions.
function(check_version requested expected)
  string(REGEX MATCH "^[0-9]+" PACKAGE_FIND_VERSION_MAJOR ${requested})
  set(PACKAGE_FIND_VERSION ${requested})
  include("${prefix}/lib/cmake/mlt/mltConfigVersion.cmake")
  if(NOT "${PACKAGE_VERSION_COMPATIBLE}" STREQUAL "${expected}")
    message(FATAL_ERROR "find_package(mlt ${requested}): compatible is '${PACKAGE_VERSION_COMPATIBLE}'")
  endif()
endfunction()
check_version(1.0 TRUE)
check_version(0.1 FALSE)
check_version(2.0 FALSE)

run("${CMAKE_COMMAND}" -S "${source_dir}/examples/basic" -B "${work_dir}/build"
  -G "${generator}" -A x64 "-DCMAKE_PREFIX_PATH=${prefix}")
run("${CMAKE_COMMAND}" --build "${work_dir}/build" --config ${config})
if(run_output MATCHES "warning")
  message(FATAL_ERROR "building against the package warns:\n${run_output}")
endif()
run("${work_dir}/build/${config}/basic.exe")
if(NOT run_output MATCHES "==== mlt: 1 leak groups, 1 blocks, 32 bytes ====\n[A-Za-z]:[^\n]*[\\/]examples[\\/]basic[\\/]main.cpp[(]6[)]: warning MLT001: 32 bytes in 1 blocks")
  message(FATAL_ERROR "unexpected report:\n${run_output}")
endif()
