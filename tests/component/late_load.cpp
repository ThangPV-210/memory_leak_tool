#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

template <class Function>
Function find_export(HMODULE plugin, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(plugin, name));
}

}  // namespace

// The plugin and the DLL it imports load after mlt.dll.
// An argument names another plugin, with a CRT of its own that cannot free the block.
int main(int argument_count, char** arguments) {
    const bool shares_crt = argument_count == 1;
    mlt_version();
    void* const block = std::malloc(24);
    const HMODULE plugin = LoadLibraryA(shares_crt ? "late_load_plugin.dll" : arguments[1]);
    const auto plugin_leak = find_export<void (*)()>(plugin, "plugin_leak");
    const auto plugin_free = find_export<void (*)(void*)>(plugin, "plugin_free");
    mlt::test::check(plugin_leak != nullptr && plugin_free != nullptr, "plugin loads");
    if (plugin_leak != nullptr && plugin_free != nullptr) {
        plugin_leak();
        shares_crt ? plugin_free(block) : std::free(block);
    }
    mlt_report();
    return mlt::test::finish();
}
