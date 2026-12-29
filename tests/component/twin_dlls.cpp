#include <windows.h>

#include <initializer_list>

#include "scenario.h"

// Both DLLs give each stack the same addresses, so only their loads tell the leaks apart.
int main() {
    mlt_version();
    HMODULE last_plugin = nullptr;
    for (const wchar_t* const name : {L"first_twin_plugin.dll", L"second_twin_plugin.dll"}) {
        const HMODULE plugin = LoadLibraryW(name);
        mlt::test::check(last_plugin == nullptr || plugin == last_plugin, "same address");
        const auto leak = reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "twin_leak"));
        // From the second block on, mlt may know the stack already.
        for (int count = 0; count < 5; ++count) {
            mlt::test::keep(leak());
        }
        last_plugin = plugin;
        FreeLibrary(plugin);
    }
    return mlt::test::finish();
}
