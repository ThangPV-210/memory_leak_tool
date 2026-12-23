#pragma once

#include <windows.h>

#include <cstddef>
#include <string_view>

namespace mlt::runtime {

// Patches CRT heap imports in every loaded module but mlt.dll; returns the hooked count.
// Also patches _execute_onexit_table, to learn when each user DLL has run its destructors.
std::size_t install_iat_hooks(HMODULE self_module, bool hook_system_modules);
// User DLLs whose global destructors have not run yet.
std::size_t pending_dll_count();
// True when an import slot of the module holds the function's address.
bool module_imports(HMODULE module, const void* function);
// True when the module's CRT startup calls exit in a shared CRT DLL, hooked or not.
bool uses_shared_exit(HMODULE module);
// True when a CRT is calling atexit handlers on this thread, so the thread holds its exit lock.
bool is_running_exit_handlers();
// User modules that seem to link the CRT statically, so none of their CRT calls can be hooked.
std::size_t static_crt_module_count();
std::string_view static_crt_module_path(std::size_t index);
// True once the process has had a user DLL without hooks, even if it is unloaded by now.
bool has_seen_unhooked_dll();

}  // namespace mlt::runtime
