#include <windows.h>

#include "replace_import.h"
#include "scenario.h"

namespace {

const char* plugin_name = "second_version_plugin.dll";
bool should_load = false;

DWORD WINAPI load_plugin(void*) {
    const HMODULE plugin = LoadLibraryA(plugin_name);
    mlt::test::check(plugin != nullptr, "the plugin loads");
    void* const block = reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"))();
    mlt::test::keep(block);
    return 0;
}

// mlt asks for it once DbgHelp has listed the modules, and before it collects the leaks.
HANDLE WINAPI load_and_get_handle(DWORD which) {
    if (should_load) {
        should_load = false;
        const HANDLE thread = CreateThread(nullptr, 0, &load_plugin, nullptr, 0, nullptr);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    return GetStdHandle(which);
}

}  // namespace

// An argument names another plugin.
int main(int argument_count, char** arguments) {
    plugin_name = argument_count > 1 ? arguments[1] : plugin_name;
    mlt_version();
    mlt::test::check(
        mlt::test::replace_import(GetModuleHandleW(L"mlt.dll"), "GetStdHandle",
                                  reinterpret_cast<void*>(&load_and_get_handle)) != nullptr,
        "mlt asks for stderr");
    should_load = true;
    mlt_report();
    mlt::test::check(!should_load, "the plugin was loaded");
    std::fprintf(stderr, "loaded\n");
    mlt_report();
    return mlt::test::finish();
}
