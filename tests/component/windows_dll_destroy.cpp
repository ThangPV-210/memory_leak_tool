#include <windows.h>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

constexpr int max_heap_count = 1000;

RtlDestroyHeapFn real_destroy = nullptr;
HANDLE dying_heap = nullptr;
void* old_block = nullptr;
bool destroys_second_heap = false;
bool is_reusing = false;

HANDLE create_heap_at_old_address() {
    for (int count = 0; count < max_heap_count; ++count) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        if (heap == dying_heap) {
            return heap;
        }
    }
    mlt::test::check(false, "a new heap gets the old address");
    return HeapCreate(0, 0, 0);
}

DWORD WINAPI reuse_heap_address(void*) {
    if (destroys_second_heap) {
        const HANDLE second_heap = create_heap_at_old_address();
        mlt::test::keep(HeapAlloc(second_heap, 0, 66));
        mlt::test::check(HeapDestroy(second_heap) != FALSE, "HeapDestroy of the second heap");
    }
    void* const new_block = HeapAlloc(create_heap_at_old_address(), 0, 65);
    mlt::test::check(new_block == old_block, "the new block gets the address of an old one");
    return 0;
}

// Runs between the end of the heap and the moment mlt drops its records.
void* NTAPI destroy_and_reuse(void* heap) {
    void* const result = real_destroy(heap);
    if (heap == dying_heap && !is_reusing) {
        is_reusing = true;
        const HANDLE thread = CreateThread(nullptr, 0, &reuse_heap_address, nullptr, 0, nullptr);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
        is_reusing = false;
    }
    return result;
}

void destroy_heap_with_blocks() {
    dying_heap = HeapCreate(0, 0, 0);
    old_block = HeapAlloc(dying_heap, 0, 65);
    mlt::test::keep(HeapAlloc(dying_heap, 0, 3000));
    mlt::test::keep(HeapAlloc(dying_heap, 0, 200'000));
    mlt::test::check(windows_heap_destroy(dying_heap) != FALSE, "HeapDestroy");
}

}  // namespace

// Only the new blocks are left, one of each round.
int main() {
    real_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    windows_replace_rtl_destroy_heap(reinterpret_cast<void*>(&destroy_and_reuse));
    destroy_heap_with_blocks();
    destroys_second_heap = true;
    destroy_heap_with_blocks();
    mlt_report();
    return mlt::test::finish();
}
