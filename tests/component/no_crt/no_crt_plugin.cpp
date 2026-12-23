#include <windows.h>

// No CRT at all: takes its memory straight from Windows.
extern "C" BOOL WINAPI plugin_entry(HINSTANCE, DWORD, LPVOID) { return TRUE; }

extern "C" __declspec(dllexport) void* no_crt_allocate() {
    return HeapAlloc(GetProcessHeap(), 0, 16);
}
