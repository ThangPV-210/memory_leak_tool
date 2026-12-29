#include <windows.h>

#include <cstdio>
#include <cstdlib>

#include "wrong_delete.h"

// Plugin host: loads mlt at runtime, so scenario.h (which imports mlt) is not used.
namespace {

int failure_count = 0;
void* volatile kept_block = nullptr;

void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "SCENARIO FAIL: %s\n", what);
        ++failure_count;
    }
}

}  // namespace

// Any argument loads the plugin after mlt.dll.
int main(int argument_count, char**) {
    if (argument_count > 1) {
        LoadLibraryW(L"mlt.dll");
    }
    const HMODULE plugin = LoadLibraryW(L"unload_plugin.dll");
    const HMODULE mlt = LoadLibraryW(L"mlt.dll");
    check(plugin != nullptr && mlt != nullptr, "plugin and mlt.dll load");
    if (plugin == nullptr || mlt == nullptr) {
        return 1;
    }
    using PluginFn = void (*)();
    const auto plugin_alloc_and_free =
        reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_alloc_and_free"));
    check(plugin_alloc_and_free != nullptr, "plugin export found");
    if (plugin_alloc_and_free != nullptr) {
        plugin_alloc_and_free();
    }
    const auto plugin_leak = reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_leak"));
    check(plugin_leak != nullptr, "plugin leak found");
    if (plugin_leak != nullptr) {
        plugin_leak();
    }
    // Neither the hooked plugin nor mlt.dll itself counts as a DLL without hooks.
    check(mlt::test::free_new_as_array(mlt), "new layer exports found");

    // A hooked module goes away before mlt.dll does.
    FreeLibrary(plugin);
    check(GetModuleHandleW(L"unload_plugin.dll") == nullptr, "plugin unloaded");
    FreeLibrary(mlt);
    check(GetModuleHandleW(L"mlt.dll") != nullptr, "mlt.dll stays pinned");

    // Our IAT still points into mlt.dll, so this crashes if it was unmapped.
    kept_block = std::malloc(64);
    std::free(kept_block);

    if (failure_count == 0) {
        std::fprintf(stderr, "SCENARIO OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}
