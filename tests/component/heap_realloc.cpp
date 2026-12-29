#include <windows.h>

#include "scenario.h"

using HeapAllocFn = void*(WINAPI*)(HANDLE, DWORD, SIZE_T);

int main() {
    const HANDLE heap = HeapCreate(0, 0, 0);
    void* const small_block = HeapAlloc(heap, 0, 16);
    void* const moved = HeapReAlloc(heap, 0, small_block, 200000);
    mlt::test::check(moved != nullptr && moved != small_block, "HeapReAlloc moves the block");

    void* const wide_block = HeapAlloc(heap, 0, 640);
    void* const shrunk = HeapReAlloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, wide_block, 80);
    mlt::test::check(shrunk == wide_block, "HeapReAlloc shrinks in place");

    void* const fixed_block = HeapAlloc(heap, 0, 48);
    void* const grown = HeapReAlloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, fixed_block, 300000);
    mlt::test::check(grown == nullptr, "HeapReAlloc cannot grow in place");

    void* const freed_block = HeapReAlloc(heap, 0, HeapAlloc(heap, 0, 16), 4000);
    mlt::test::check(HeapFree(heap, 0, freed_block) != FALSE, "HeapFree of a resized block");

    // Its owner may free it unseen, so resizing it here must not start tracking it.
    const auto unseen_alloc = reinterpret_cast<HeapAllocFn>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "HeapAlloc"));
    mlt::test::keep(HeapReAlloc(heap, 0, unseen_alloc(heap, 0, 16), 5000));
    mlt::test::keep(HeapReAlloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, unseen_alloc(heap, 0, 640), 80));
    mlt_report();
    return mlt::test::finish();
}
