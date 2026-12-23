#include <windows.h>

#include "scenario.h"

namespace {

HMODULE load_version(const wchar_t* version_path) {
    mlt::test::check(CopyFileW(version_path, L"replaced_plugin.dll", FALSE), "the file is written");
    const HMODULE plugin = LoadLibraryW(L"replaced_plugin.dll");
    mlt::test::check(plugin != nullptr, "the plugin loads");
    if (plugin != nullptr) {
        mlt::test::keep(reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"))());
    }
    return plugin;
}

}  // namespace

// Another build of a DLL takes over the path and the address of the first one.
int main() {
    mlt_version();
    const HMODULE first_version = load_version(L"first_version_plugin.dll");
    mlt_report();
    FreeLibrary(first_version);
    const HMODULE second_version = load_version(L"second_version_plugin.dll");
    mlt::test::check(second_version == first_version, "both versions load at the same address");
    return mlt::test::finish();
}
