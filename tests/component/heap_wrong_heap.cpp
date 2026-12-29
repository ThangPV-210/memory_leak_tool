#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

HANDLE heap = nullptr;
HANDLE other_heap = nullptr;

void check_refused(BOOL freed) {
    mlt::test::check(freed == FALSE && GetLastError() == ERROR_INVALID_PARAMETER,
                     "HeapFree fails on the wrong heap");
}

void check_alive(HANDLE owner, void* block) {
    mlt::test::check(HeapValidate(owner, 0, block) != FALSE, "the block is still alive");
    mlt::test::check(HeapFree(owner, 0, block) != FALSE, "the owner frees the block");
}

}  // namespace

// Without mlt every wrong call here ends the process.
int main() {
    heap = HeapCreate(0, 0, 0);
    other_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(other_heap, 0, 8));

    void* block = HeapAlloc(heap, 0, 40);
    check_refused(HeapFree(other_heap, 0, block));
    check_alive(heap, block);

    block = HeapAlloc(GetProcessHeap(), 0, 48);
    check_refused(HeapFree(heap, 0, block));
    check_alive(GetProcessHeap(), block);

    block = HeapAlloc(heap, 0, 56);
    mlt::test::check(HeapReAlloc(other_heap, 0, block, 500) == nullptr, "HeapReAlloc fails");
    check_alive(heap, block);

    block = std::malloc(64);
    check_refused(HeapFree(heap, 0, block));
    std::free(block);

    block = HeapAlloc(heap, 0, 72);
    std::free(block);
    check_alive(heap, block);

    block = HeapAlloc(heap, 0, 80);
    mlt::test::check(std::realloc(block, 500) == nullptr, "realloc fails");
    check_alive(heap, block);

    // Checking the block must survive a handle that leads nowhere any more.
    const HANDLE dead_heap = HeapCreate(0, 0, 0);
    HeapDestroy(dead_heap);
    block = HeapAlloc(heap, 0, 88);
    check_refused(HeapFree(dead_heap, 0, block));

    mlt::test::check(HeapReAlloc(other_heap, HEAP_REALLOC_IN_PLACE_ONLY, block, 8) == nullptr,
                     "HeapReAlloc in place fails");
    mlt::test::check(GetLastError() == ERROR_INVALID_PARAMETER, "HeapReAlloc sets the error");

    // The last block was never freed, so it must still be listed as a leak.
    HeapFree(other_heap, 0, mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
