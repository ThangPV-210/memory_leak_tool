#include <windows.h>

#include <initializer_list>

#include "scenario.h"

int main() {
    const HANDLE heap = HeapCreate(0, 0, 0);
    const HANDLE unlocked_heap = HeapCreate(HEAP_NO_SERIALIZE, 0, 0);
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 24));
    mlt::test::keep(HeapAlloc(heap, HEAP_ZERO_MEMORY, 40));
    mlt::test::keep(HeapAlloc(unlocked_heap, HEAP_NO_SERIALIZE, 56));
    for (const HANDLE owner : {GetProcessHeap(), heap, unlocked_heap}) {
        void* const block = HeapAlloc(owner, 0, 100);
        mlt::test::check(HeapFree(owner, 0, block) != FALSE, "HeapFree of a live block");
        mlt::test::check(HeapFree(owner, 0, nullptr) != FALSE, "HeapFree of null");
    }
    mlt_report();
    return mlt::test::finish();
}
