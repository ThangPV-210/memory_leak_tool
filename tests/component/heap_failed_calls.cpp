#include <windows.h>

#include <malloc.h>

#include <cstdint>

#include "scenario.h"

namespace {

constexpr DWORD untouched_error = 4321;

void check_last_error(DWORD expected, const char* what) {
    mlt::test::check(GetLastError() == expected, what);
}

}  // namespace

// Calls that fail leave a block with its heap, so HeapDestroy still takes it off the report.
int main() {
    const HANDLE other_heap = HeapCreate(0, 0, 0);
    const HANDLE heap = HeapCreate(0, 0, 0);
    void* const kept_block = HeapAlloc(heap, 0, 48);
    mlt::test::check(HeapReAlloc(heap, 0, kept_block, SIZE_MAX / 2) == nullptr,
                     "a huge HeapReAlloc fails");

    void* const block = HeapAlloc(heap, 0, 56);
    SetLastError(untouched_error);
    mlt::test::check(HeapFree(other_heap, 0, block) == FALSE, "HeapFree fails on the wrong heap");
    check_last_error(ERROR_INVALID_PARAMETER, "HeapFree says why");
    SetLastError(untouched_error);
    mlt::test::check(HeapReAlloc(other_heap, 0, block, 500) == nullptr, "so does HeapReAlloc");
    check_last_error(ERROR_INVALID_PARAMETER, "HeapReAlloc says why");

    void* const freed_block = HeapAlloc(heap, 0, 64);
    SetLastError(untouched_error);
    mlt::test::check(HeapFree(heap, 0, freed_block) != FALSE, "HeapFree of a valid block");
    check_last_error(untouched_error, "a valid HeapFree keeps the last error");
    mlt::test::check(HeapDestroy(heap) != FALSE, "HeapDestroy");

    void* const plain_block = HeapAlloc(GetProcessHeap(), 0, 72);
    _aligned_free(plain_block);
    mlt::test::check(HeapFree(GetProcessHeap(), 0, plain_block) != FALSE, "the block is alive");
    mlt_report();
    return mlt::test::finish();
}
