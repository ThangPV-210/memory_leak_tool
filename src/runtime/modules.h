#pragma once

#include <windows.h>

#include <cstddef>
#include <string_view>

#include "core/module_list.h"

namespace mlt::runtime {

// Call after init_registry.
void init_modules();
const core::ModuleList& module_list();
// Lists the module as loaded; the path is UTF-8. Returns nullptr without memory.
core::ModuleEntry* add_module(HMODULE module, std::string_view path);
// The entry stays, so its leaks keep a name.
void mark_module_unloaded(HMODULE module);

// Counts a module once, however often it is loaded; entry may be null.
void note_hooked_module(core::ModuleEntry* entry);
std::size_t hooked_module_count();

// User modules that seem to link the CRT statically, so none of their CRT calls can be hooked.
std::size_t static_crt_module_count();
std::string_view static_crt_module_path(std::size_t index);

// User DLLs whose global destructors have not run yet.
std::size_t pending_dll_count();
// The same without the DLLs loaded while the program ran.
std::size_t pending_start_dll_count();
// Returns false when the module at the address was not pending.
bool finish_pending_dll(const void* address);

}  // namespace mlt::runtime
