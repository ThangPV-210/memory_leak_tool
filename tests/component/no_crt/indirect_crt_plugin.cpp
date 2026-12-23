#include <windows.h>

extern "C" __declspec(dllimport) void plugin_alloc_and_free();

extern "C" BOOL WINAPI plugin_entry(HINSTANCE, DWORD, LPVOID) { return TRUE; }

// Reaches the CRT only through another DLL.
extern "C" __declspec(dllexport) void indirect_alloc_and_free() { plugin_alloc_and_free(); }
