#include <windows.h>

#include <cstdlib>

extern "C" BOOL WINAPI _DllMainCRTStartup(HINSTANCE module, DWORD reason, void* reserved);

// Unloads without its CRT, so nothing tells mlt that the destructors are done.
extern "C" BOOL WINAPI start_without_end(HINSTANCE module, DWORD reason, void* reserved) {
    return reason == DLL_PROCESS_DETACH || _DllMainCRTStartup(module, reason, reserved);
}

extern "C" __declspec(dllexport) void plugin_use_heap() { std::free(std::malloc(8)); }
