#include <windows.h>

#include <algorithm>
#include <iterator>

#include "scenario.h"

namespace {

HANDLE old_handles[100];

bool is_old_handle(HANDLE heap) {
    return std::find(std::begin(old_handles), std::end(old_handles), heap) != std::end(old_handles);
}

// Each heap dies with live blocks, and most new heaps get the handle of an old one.
void churn_heaps() {
    int reused_count = 0;
    for (HANDLE& handle : old_handles) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        reused_count += is_old_handle(heap) ? 1 : 0;
        for (int index = 0; index < 100; ++index) {
            mlt::test::keep(HeapAlloc(heap, 0, 32));
        }
        mlt::test::check(HeapDestroy(heap) != FALSE, "HeapDestroy");
        handle = heap;
    }
    mlt::test::check(reused_count > 0, "a heap handle was reused");
}

}  // namespace

int main() {
    const HANDLE kept_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(kept_heap, 0, 72));
    churn_heaps();

    HANDLE last_heap = HeapCreate(0, 0, 0);
    for (int round = 0; round < 1000 && !is_old_handle(last_heap); ++round) {
        last_heap = HeapCreate(0, 0, 0);
    }
    mlt::test::check(is_old_handle(last_heap), "the last heap has an old handle");
    mlt::test::keep(HeapAlloc(last_heap, 0, 88));

    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 104));
    mlt::test::check(HeapDestroy(GetProcessHeap()) == FALSE, "the process heap stays");
    mlt_report();
    return mlt::test::finish();
}
