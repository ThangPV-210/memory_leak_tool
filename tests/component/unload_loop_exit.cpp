#include <windows.h>

#include <cstdlib>

#include "dll_main_plugin.h"
#include "scenario.h"

namespace {

DWORD WINAPI load_and_unload(void*) {
    for (;;) {
        const HMODULE plugin = LoadLibraryW(L"dll_main_plugin.dll");
        if (plugin != nullptr) {
            FreeLibrary(plugin);
        }
    }
}

}  // namespace

int main() {
    mlt::test::keep(std::malloc(24));
    mlt::test::start_thread(&load_and_unload);
    mlt::test::start_thread(&load_and_unload);
    Sleep(30);
    mlt_version();
    return mlt::test::finish();
}
