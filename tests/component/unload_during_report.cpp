#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

HMODULE plugin = nullptr;
HANDLE unload_started = nullptr;
HANDLE reporter = nullptr;

template <class Function>
Function plugin_export(const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(plugin, name));
}

DWORD WINAPI report_during_unload(void*) {
    WaitForSingleObject(unload_started, INFINITE);
    mlt_report();
    return 0;
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct LateUnload {
    ~LateUnload() {
        if (plugin == nullptr) {
            return;
        }
        FreeLibrary(plugin);
        // Lets the reporter release the symbols, so ExitProcess kills no lock owner.
        WaitForSingleObject(reporter, INFINITE);
        mlt::test::finish();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUnload late_unload;

}  // namespace

int main() {
    plugin = LoadLibraryW(L"slow_unload_plugin.dll");
    // Loads mlt.dll only now, so the exit report waits for a DLL that FreeLibrary can unload.
    mlt_version();
    unload_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    plugin_export<void (*)(HANDLE)>("plugin_signal_unload")(unload_started);
    plugin_export<void (*)()>("plugin_leak_block")();
    mlt::test::keep(std::malloc(24));
    reporter = CreateThread(nullptr, 0, &report_during_unload, nullptr, 0, nullptr);
    return 0;
}
