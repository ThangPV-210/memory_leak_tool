#include <windows.h>

#include "scenario.h"

namespace {

HMODULE load_and_leak(const wchar_t* name) {
    const HMODULE plugin = LoadLibraryW(name);
    const auto leak = reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"));
    mlt::test::check(leak != nullptr, "the plugin loads");
    if (leak != nullptr) {
        mlt::test::keep(leak());
    }
    return plugin;
}

}  // namespace

// The second plugin takes the address of the first one before mlt.dll sends its first scan.
int main() {
    mlt_version();
    const HMODULE first = load_and_leak(L"first_version_plugin.dll");
    FreeLibrary(first);
    mlt::test::check(load_and_leak(L"second_version_plugin.dll") == first,
                     "both plugins load at the same address");
    Sleep(2500);
    return mlt::test::finish();
}
