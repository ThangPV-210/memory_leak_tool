#include <windows.h>

#include <cstdio>
#include <cstdlib>

// Plugin host: loads the plugin before mlt.dll, so mlt.dll detaches first at exit.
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

int main() {
    const HMODULE plugin = LoadLibraryW(L"global_plugin.dll");
    const HMODULE mlt = LoadLibraryW(L"mlt.dll");
    check(plugin != nullptr && mlt != nullptr, "plugin and mlt.dll load");
    if (plugin == nullptr || mlt == nullptr) {
        return 1;
    }
    using PluginFn = void (*)();
    const auto plugin_keep_block =
        reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_keep_block"));
    const auto plugin_leak_block =
        reinterpret_cast<PluginFn>(GetProcAddress(plugin, "plugin_leak_block"));
    check(plugin_keep_block != nullptr && plugin_leak_block != nullptr, "plugin exports found");
    if (plugin_keep_block == nullptr || plugin_leak_block == nullptr) {
        return 1;
    }
    plugin_keep_block();
    plugin_leak_block();

    // Real leak in the exe; it was loaded before mlt.dll, so its malloc is hooked.
    kept_block = std::malloc(24);

    if (failure_count == 0) {
        std::fprintf(stderr, "SCENARIO OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}
