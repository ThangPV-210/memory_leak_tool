#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) HMODULE early_plugin();

// This mlt.dll gets no notice of loads and unloads, so it must ask the loader about each DLL.
int main(int, char** arguments) {
    mlt::test::keep(std::malloc(32));
    mlt::test::check(early_plugin() != nullptr, "plugin loads before mlt");
    FreeLibrary(early_plugin());
    mlt::test::check(GetModuleHandleW(L"silent_unload_plugin.dll") == nullptr, "plugin unloads");
    // Loads that mlt does not see must not harm it either.
    for (int round = 0; round < 100; ++round) {
        const HMODULE plugin = LoadLibraryA(arguments[1]);
        mlt::test::check(plugin != nullptr, "unseen plugin loads");
        FreeLibrary(plugin);
    }
    return mlt::test::finish();
}
