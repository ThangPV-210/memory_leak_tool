#pragma once

#include <windows.h>

#include <cstddef>
#include <string_view>

#include "core/module_list.h"

namespace mlt::runtime {

// Call after init_registry.
void init_modules();
// The user modules that were loaded when mlt.dll started, mlt.dll itself left out.
const core::ModuleList& module_list();
// For one thread at a time; the path is UTF-8. Returns nullptr without memory.
core::ModuleEntry* add_module(HMODULE module, std::string_view path);
// Asks the loader, as the module may have been unloaded.
bool is_module_loaded(const core::ModuleEntry& entry);

// User DLLs whose global destructors have not run yet.
std::size_t pending_dll_count();
// The DLL at the address has run its global destructors. True when it was the last pending one.
bool finish_pending_dll(const void* address);

}  // namespace mlt::runtime
