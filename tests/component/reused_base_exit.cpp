#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

HMODULE first_plugin = nullptr;

void leak_first() { mlt::test::keep(std::malloc(24)); }
void leak_second() { mlt::test::keep(std::malloc(40)); }

void call_plugin(HMODULE plugin, void (*callback)()) {
    reinterpret_cast<int (*)(void (*)())>(GetProcAddress(plugin, "plugin_call"))(callback);
}

// Runs after the symbols were loaded and before the report prints.
void swap_plugins() {
    FreeLibrary(first_plugin);
    const HMODULE second_plugin = LoadLibraryW(L"second_base_plugin.dll");
    mlt::test::check(second_plugin == first_plugin, "both plugins load at the same address");
    call_plugin(second_plugin, &leak_second);
    mlt::test::finish();
}

}  // namespace

int main() {
    mlt_version();
    first_plugin = LoadLibraryW(L"first_base_plugin.dll");
    call_plugin(first_plugin, &leak_first);
    std::atexit(&swap_plugins);
    return 0;
}
