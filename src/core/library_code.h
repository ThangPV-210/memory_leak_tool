#pragma once

#include <string_view>

namespace mlt::core {

// True for a source file of the CRT, the STL or the Windows SDK, as a PDB names it.
bool is_library_source(std::string_view file);
// True for the file name of a CRT or STL DLL.
bool is_crt_module_name(std::string_view name);
bool is_crt_module_name(std::wstring_view name);

}  // namespace mlt::core
