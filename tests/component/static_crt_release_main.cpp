#include <windows.h>

#include <cstdlib>

#include "scenario.h"

extern "C" void* owner_alloc(HANDLE heap, SIZE_T size);
extern "C" void static_crt_heap_leak(HANDLE heap);
extern "C" void* static_crt_resize(HANDLE heap, void* block, SIZE_T size);
extern "C" void static_crt_free(HANDLE heap, void* block);
extern "C" void static_crt_destroy(HANDLE heap);

int main() {
    // Makes a /MD exe count as hooked in both configs.
    void* const crt_block = std::malloc(24);
    mlt::test::keep(crt_block);
    std::free(crt_block);
    const HANDLE heap = HeapCreate(0, 0, 0);
    const HANDLE destroyed_heap = HeapCreate(0, 0, 0);
    static_crt_heap_leak(heap);
    static_crt_free(heap, owner_alloc(heap, 64));
    static_crt_free(GetProcessHeap(), owner_alloc(GetProcessHeap(), 72));
    mlt::test::keep(owner_alloc(destroyed_heap, 80));
    static_crt_destroy(destroyed_heap);

    void* const block = owner_alloc(heap, 56);
    void* const resized = static_crt_resize(heap, block, 300000);
    mlt::test::check(resized != nullptr && resized != block, "HeapReAlloc moves the block");
    mlt_report();
    return mlt::test::finish();
}
