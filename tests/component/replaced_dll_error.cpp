#include <windows.h>

#include "scenario.h"

namespace {

HMODULE free_twice_in(const wchar_t* path) {
    const HMODULE plugin = LoadLibraryW(path);
    mlt::test::check(plugin != nullptr, "the plugin loads");
    if (plugin != nullptr) {
        reinterpret_cast<void (*)()>(GetProcAddress(plugin, "plugin_free_twice"))();
    }
    return plugin;
}

}  // namespace

// The second DLL makes the same mistake at the address where the first one made it.
int main() {
    mlt_version();
    const HMODULE first_plugin = free_twice_in(L"first_version_plugin.dll");
    FreeLibrary(first_plugin);
    const HMODULE second_plugin = free_twice_in(L"second_version_plugin.dll");
    mlt::test::check(second_plugin == first_plugin, "both DLLs load at the same address");
    return mlt::test::finish();
}
