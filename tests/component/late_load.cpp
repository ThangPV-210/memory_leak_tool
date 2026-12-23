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
int main() {
    mlt_version();
    void* const block = std::malloc(24);
    const HMODULE plugin = LoadLibraryW(L"late_load_plugin.dll");
    const auto plugin_leak = find_export<void (*)()>(plugin, "plugin_leak");
    const auto plugin_free = find_export<void (*)(void*)>(plugin, "plugin_free");
    mlt::test::check(plugin_leak != nullptr && plugin_free != nullptr, "plugin loads");
    if (plugin_leak != nullptr && plugin_free != nullptr) {
        plugin_leak();
        plugin_free(block);
    }
    mlt_report();
    return mlt::test::finish();
}
