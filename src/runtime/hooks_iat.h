#pragma once

#include <windows.h>

#include <cstddef>

namespace mlt::runtime {

// Patches CRT heap imports in every loaded module but mlt.dll; returns the hooked count.
std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules);

}  // namespace mlt::runtime
