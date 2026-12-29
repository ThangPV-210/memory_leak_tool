#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "scenario.h"

namespace {

std::atomic<int> load_count{0};

DWORD WINAPI reload_plugin(void*) {
    for (;;) {
        const HMODULE plugin = LoadLibraryW(L"held_block_plugin.dll");
        if (plugin == nullptr) {
            mlt::test::check(false, "plugin loads");
            return 1;
        }
        ++load_count;
        FreeLibrary(plugin);
    }
}

}  // namespace

// The process ends while a thread keeps loading and unloading a DLL.
int main() {
    mlt::test::keep(std::malloc(32));
    CloseHandle(CreateThread(nullptr, 0, &reload_plugin, nullptr, 0, nullptr));
    while (load_count < 3) {
        Sleep(0);
    }
    return mlt::test::finish();
}
