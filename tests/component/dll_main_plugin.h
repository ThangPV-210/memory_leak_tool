#pragma once

#include <windows.h>

// Loaded at runtime, so the exit report waits for no DLL and prints before ExitProcess.
namespace mlt::test {

inline HMODULE dll_main_plugin = nullptr;

inline void load_dll_main_plugin() { dll_main_plugin = LoadLibraryW(L"dll_main_plugin.dll"); }

template <class Function>
Function plugin_export(const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(dll_main_plugin, name));
}

inline void on_plugin_unload(void (*callback)()) {
    plugin_export<void (*)(void (*)())>("plugin_on_unload")(callback);
}

inline void on_plugin_thread_attach(void (*callback)()) {
    plugin_export<void (*)(void (*)())>("plugin_on_thread_attach")(callback);
}

// Never ends, so the process does not kill it inside the CRT.
inline DWORD WINAPI unload_plugin_and_stay(void*) {
    FreeLibrary(dll_main_plugin);
    Sleep(INFINITE);
    return 0;
}

inline void start_thread(LPTHREAD_START_ROUTINE entry) {
    CloseHandle(CreateThread(nullptr, 0, entry, nullptr, 0, nullptr));
}

}  // namespace mlt::test
