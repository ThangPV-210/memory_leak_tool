#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) int* plugin_new_number();

// The plugin is hooked and the late DLL belongs to Windows, so every mismatch is still certain.
int main() {
    mlt::test::check(LoadLibraryW(L"winmm.dll") != nullptr, "a Windows DLL loads");
    delete plugin_new_number();
    mlt::test::keep(new int(1));
    std::free(mlt::test::kept_block);
    mlt::test::keep(std::malloc(24));
    delete static_cast<int*>(mlt::test::kept_block);
    mlt::test::keep(new int(2));
    delete[] static_cast<int*>(mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
