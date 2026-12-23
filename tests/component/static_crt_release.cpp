#include <windows.h>

// Work after a call keeps it from becoming a tail call, which would hide this module's frame.
static void* volatile last_block = nullptr;

// Built with /MT, so mlt does not list this block.
extern "C" __declspec(dllexport) void static_crt_heap_leak(HANDLE heap) {
    last_block = HeapAlloc(heap, 0, 40);
}

extern "C" __declspec(dllexport) void* static_crt_resize(HANDLE heap, void* block, SIZE_T size) {
    void* const resized = HeapReAlloc(heap, 0, block, size);
    last_block = resized;
    return resized;
}

extern "C" __declspec(dllexport) void static_crt_free(HANDLE heap, void* block) {
    HeapFree(heap, 0, block);
}

extern "C" __declspec(dllexport) void static_crt_destroy(HANDLE heap) { HeapDestroy(heap); }
