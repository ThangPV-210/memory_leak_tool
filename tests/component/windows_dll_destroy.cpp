#include <windows.h>

#include "fixed_heap.h"
#include "scenario.h"
#include "windows_plugin.h"

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

RtlDestroyHeapFn real_destroy = nullptr;
FixedHeapMemory heap_memory;
HANDLE dying_heap = nullptr;
void* old_block = nullptr;
bool destroys_second_heap = false;
bool is_reusing = false;

DWORD WINAPI reuse_heap_address(void*) {
    if (destroys_second_heap) {
        const HANDLE second_heap = heap_memory.create_heap();
        mlt::test::keep(HeapAlloc(second_heap, 0, 66));
        mlt::test::check(HeapDestroy(second_heap) != FALSE, "HeapDestroy of the second heap");
    }
    void* const new_block = HeapAlloc(heap_memory.create_heap(), 0, 65);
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
    heap_memory = FixedHeapMemory();
    dying_heap = heap_memory.create_heap();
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
