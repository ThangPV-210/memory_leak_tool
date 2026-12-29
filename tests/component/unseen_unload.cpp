#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) HMODULE early_plugin();

// The plugin goes without a call that tells mlt. The second mlt.dll gets no notice of loads and
// unloads either, so it must ask the loader whether the plugin is there.
int main(int, char** arguments) {
    mlt::test::keep(std::malloc(32));
    mlt::test::check(early_plugin() != nullptr, "plugin loads before mlt");
    FreeLibrary(early_plugin());
    mlt::test::check(GetModuleHandleW(L"silent_unload_plugin.dll") == nullptr, "plugin unloads");
    // Loads that the second mlt.dll does not see must not harm it.
    for (int round = 0; round < 100; ++round) {
        const HMODULE plugin = LoadLibraryA(arguments[1]);
        mlt::test::check(plugin != nullptr, "later plugin loads");
        FreeLibrary(plugin);
    }
    return mlt::test::finish();
}
