#include <windows.h>

#include <cstdlib>

#include "scenario.h"

// The release CRT takes its blocks from the process heap, so these pairs work and are no error.
int main() {
    const HANDLE process_heap = GetProcessHeap();
    std::free(HeapAlloc(process_heap, 0, 40));
    ::operator delete(HeapAlloc(process_heap, 0, 48));
    std::free(std::realloc(HeapAlloc(process_heap, 0, 56), 5000));
    mlt::test::check(HeapFree(process_heap, 0, std::malloc(64)) != FALSE, "HeapFree of malloc");
    void* const resized = HeapReAlloc(process_heap, 0, std::malloc(72), 6000);
    mlt::test::check(resized != nullptr, "HeapReAlloc of malloc");
    std::free(resized);
    mlt_report();
    return mlt::test::finish();
}
