#include <windows.h>

extern "C" __declspec(dllexport) void* owner_alloc(HANDLE heap, SIZE_T size) {
    return HeapAlloc(heap, 0, size);
}
