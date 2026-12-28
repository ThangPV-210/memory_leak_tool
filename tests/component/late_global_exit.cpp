#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

#ifndef PLUGIN_NAME
#define PLUGIN_NAME L"global_plugin.dll"
#endif

namespace {

void call_plugin(HMODULE plugin, const char* name) {
    const auto function = reinterpret_cast<void (*)()>(GetProcAddress(plugin, name));
    mlt::test::check(function != nullptr, name);
    if (function != nullptr) {
        function();
    }
}

}  // namespace

// Usage: exit to call it, unload to run the destructor of the plugin before, or nothing.
int main(int argument_count, char** arguments) {
    const char* const mode = argument_count > 1 ? arguments[1] : "";
    mlt_version();
    const HMODULE plugin = LoadLibraryW(PLUGIN_NAME);
    call_plugin(plugin, "plugin_keep_block");
    call_plugin(plugin, "plugin_leak_block");
    mlt::test::keep(std::malloc(24));
    if (std::strcmp(mode, "unload") == 0) {
        FreeLibrary(plugin);
        mlt::test::check(GetModuleHandleW(PLUGIN_NAME) == nullptr, "plugin unloads");
    }
    if (std::strcmp(mode, "exit") == 0) {
        std::exit(mlt::test::finish());
    }
    return mlt::test::finish();
}
