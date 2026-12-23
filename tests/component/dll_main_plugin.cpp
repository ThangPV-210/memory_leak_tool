#include <windows.h>

#include <cstdlib>

namespace {

void (*on_thread_attach)() = nullptr;
void (*on_unload)() = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_on_thread_attach(void (*callback)()) {
    on_thread_attach = callback;
}

extern "C" __declspec(dllexport) void plugin_on_unload(void (*callback)()) { on_unload = callback; }

extern "C" __declspec(dllexport) void plugin_exit() { std::exit(0); }

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID reserved) {
    if (reason == DLL_THREAD_ATTACH && on_thread_attach != nullptr) {
        on_thread_attach();
    }
    // The CRT runs its atexit table next, which needs the lock that exit holds.
    if (reason == DLL_PROCESS_DETACH && reserved == nullptr && on_unload != nullptr) {
        on_unload();
    }
    return TRUE;
}
