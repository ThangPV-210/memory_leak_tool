#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) HMODULE early_plugin();

// The plugin goes without a call that tells mlt, so mlt must ask the loader whether it is there.
int main() {
    mlt::test::keep(std::malloc(32));
    mlt::test::check(early_plugin() != nullptr, "plugin loads before mlt");
    FreeLibrary(early_plugin());
    mlt::test::check(GetModuleHandleW(L"silent_unload_plugin.dll") == nullptr, "plugin unloads");
    return mlt::test::finish();
}
