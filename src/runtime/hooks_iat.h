#pragma once

#include <windows.h>

#include <cstddef>

namespace mlt::runtime {

// Patches CRT heap imports in every loaded module but mlt.dll; returns the hooked count.
std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules);
// Writes the original addresses back into every slot still pointing at a hook.
void remove_iat_hooks();

}  // namespace mlt::runtime
