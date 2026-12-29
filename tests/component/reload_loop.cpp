#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

constexpr int round_count = 3000;

template <class Function>
Function find_export(HMODULE plugin, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(plugin, name));
}

}  // namespace

// Each round loads the plugin again, and blocks go both ways.
int main() {
    mlt_version();
    for (int round = 0; round < round_count; ++round) {
        const HMODULE plugin = LoadLibraryW(L"first_version_plugin.dll");
        const auto allocate_there = find_export<void* (*)()>(plugin, "plugin_leak");
        const auto free_there = find_export<void (*)(void*)>(plugin, "plugin_free");
        if (allocate_there == nullptr || free_there == nullptr) {
            mlt::test::check(false, "the plugin loads");
            break;
        }
        free_there(std::malloc(32));
        std::free(allocate_there());
        FreeLibrary(plugin);
    }
    mlt::test::check(GetModuleHandleW(L"first_version_plugin.dll") == nullptr,
                     "the plugin unloads");
    mlt::test::keep(std::malloc(16));
    return mlt::test::finish();
}
