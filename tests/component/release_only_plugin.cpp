#include <windows.h>

// A module that exports _initterm is a CRT to mlt, so its own HeapAlloc blocks stay unlisted.
extern "C" __declspec(dllexport) void fake_initterm() {}
#pragma comment(linker, "/EXPORT:_initterm=fake_initterm")

// Work after a call keeps it from becoming a tail call, which would hide the plugin's frame.
static void* volatile last_block = nullptr;

extern "C" __declspec(dllexport) void* plugin_alloc(HANDLE heap, SIZE_T size) {
    return HeapAlloc(heap, 0, size);
}

extern "C" __declspec(dllexport) void* plugin_resize(HANDLE heap, void* block, SIZE_T size) {
    void* const resized = HeapReAlloc(heap, 0, block, size);
    last_block = resized;
    return resized;
}

extern "C" __declspec(dllexport) void plugin_free(HANDLE heap, void* block) {
    HeapFree(heap, 0, block);
}
