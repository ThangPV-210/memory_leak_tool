#pragma once

#include <windows.h>

#include <cstddef>

#include "runtime/loaded_modules.h"

namespace mlt::runtime {

// Patches CRT heap imports in every loaded module but mlt.dll; returns the hooked count. Call after
// init_modules, with the same loaded.
// Also patches _execute_onexit_table, to learn when each user DLL has run its destructors.
std::size_t install_iat_hooks(HMODULE self_module, LoadedModules& loaded, bool hook_system_modules);
// True when an import slot of the module holds the function's address.
bool module_imports(HMODULE module, const void* function);
// True when the module's CRT startup calls exit in a shared CRT DLL, hooked or not.
bool uses_shared_exit(HMODULE module);
// True when a CRT is calling atexit handlers on this thread, so the thread holds its exit lock.
bool is_running_exit_handlers();

// True once the process has had a user DLL without hooks, even if it is unloaded by now.
bool has_seen_unhooked_dll();

}  // namespace mlt::runtime
