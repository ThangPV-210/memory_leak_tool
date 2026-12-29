#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

#ifdef START_PLUGIN
extern "C" __declspec(dllimport) void plugin_end_in_destructor(const char* way);
#endif

// Usage: WAY. The destructor of a DLL then ends the process that way, before the exit report.
int main(int argument_count, char** arguments) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    mlt_version();
#ifndef START_PLUGIN
    const auto plugin_end_in_destructor = reinterpret_cast<void (*)(const char*)>(
        GetProcAddress(LoadLibraryW(L"ending_plugin.dll"), "plugin_end_in_destructor"));
#endif
    plugin_end_in_destructor(argument_count > 1 ? arguments[1] : "");
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
