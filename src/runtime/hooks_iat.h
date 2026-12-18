#pragma once

#include <windows.h>

#include <cstddef>

namespace mlt::runtime {

// Patches CRT heap imports in every loaded module but mlt.dll; returns the hooked count.
std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules);
// True when an import slot of the module holds the function's address.
bool module_imports(HMODULE module, const void* function);

}  // namespace mlt::runtime
