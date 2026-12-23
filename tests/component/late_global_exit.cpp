#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

void call_plugin(HMODULE plugin, const char* name) {
    const auto function = reinterpret_cast<void (*)()>(GetProcAddress(plugin, name));
    mlt::test::check(function != nullptr, name);
    if (function != nullptr) {
        function();
    }
}

}  // namespace

// Any argument unloads the plugin before the exit, which runs its destructor then.
int main(int argument_count, char**) {
    mlt_version();
    const HMODULE plugin = LoadLibraryW(L"global_plugin.dll");
    call_plugin(plugin, "plugin_keep_block");
    call_plugin(plugin, "plugin_leak_block");
    mlt::test::keep(std::malloc(24));
    if (argument_count > 1) {
        FreeLibrary(plugin);
        mlt::test::check(GetModuleHandleW(L"global_plugin.dll") == nullptr, "plugin unloads");
    }
    return mlt::test::finish();
}
