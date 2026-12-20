#include <windows.h>

#include <corecrt_startup.h>

// Skips the CRT's DLL startup, so no atexit table runs when this DLL detaches.
extern "C" BOOL WINAPI custom_entry(HINSTANCE, DWORD, LPVOID) { return TRUE; }

// Imports _execute_onexit_table without the startup code that calls it on detach.
extern "C" __declspec(dllexport) int plugin_run_table(_onexit_table_t* table) {
    return _execute_onexit_table(table);
}
