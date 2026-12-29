#pragma once

#include <windows.h>

#include <cstddef>
#include <string_view>

#include "core/module_list.h"
#include "runtime/loaded_modules.h"

namespace mlt::runtime {

// Call after init_registry. Allocates the room for every loaded module, in the list and in loaded,
// so nothing can fail once the first one is patched. Returns false without memory.
bool init_modules(LoadedModules& loaded);
const core::ModuleList& module_list();
// Lists the module as loaded; the path is UTF-8. See ModuleList::add for a null result.
core::ModuleEntry* add_module(HMODULE module, std::string_view path,
                              const core::ModuleFlags& flags);
// The entry stays, so its leaks keep a name.
void mark_module_unloaded(HMODULE module);
// Asks the loader, which may have unloaded the module without telling mlt.
bool is_module_present(const core::ModuleEntry& entry);

// Counts a module once, however often it is loaded; entry may be null.
void note_hooked_module(core::ModuleEntry* entry);
std::size_t hooked_module_count();
// Notes a load of a late DLL that the list had no room for, so mlt does not see its allocations.
void note_unlisted_dll();
std::size_t unlisted_dll_count();

// User DLLs whose global destructors have not run yet.
std::size_t pending_dll_count();
// The same without the DLLs loaded while the program ran.
std::size_t pending_start_dll_count();
// Whether a user DLL has loaded while the program ran, even one that is gone.
bool has_late_dlls();
// Returns false when the module at the address was not pending.
bool finish_pending_dll(const void* address);

}  // namespace mlt::runtime
