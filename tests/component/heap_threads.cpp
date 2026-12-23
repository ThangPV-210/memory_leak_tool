#include <windows.h>

#include <thread>
#include <vector>

#include "scenario.h"

namespace {

constexpr int thread_count = 8;
constexpr int heaps_per_thread = 50;
constexpr int blocks_per_heap = 200;
constexpr int short_heaps_per_thread = 4000;
constexpr int kept_heap_interval = 40;

// Every heap dies with live blocks while the other threads get the same handles and addresses.
void churn_heaps() {
    for (int round = 0; round < heaps_per_thread; ++round) {
        const HANDLE heap = HeapCreate(HEAP_NO_SERIALIZE, 0, 0);
        for (int index = 0; index < blocks_per_heap; ++index) {
            void* const block = HeapAlloc(heap, 0, 32);
            if (index % 2 == 0) {
                HeapFree(heap, 0, block);
            } else if (index % 5 == 0) {
                HeapReAlloc(heap, 0, block, 3000);
            }
        }
        // Must survive the HeapDestroy calls of every thread.
        HeapAlloc(GetProcessHeap(), 0, 24);
        HeapDestroy(heap);
    }
}

// A heap often gets its handle right after another thread destroyed the last heap that had it.
// Its records must not go away with those of the old heap.
void reuse_handles() {
    for (int round = 0; round < short_heaps_per_thread; ++round) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        mlt::test::keep(HeapAlloc(heap, 0, 40));
        if (round % kept_heap_interval != 0) {
            HeapDestroy(heap);
        }
    }
}

}  // namespace

int main() {
    {
        std::vector<std::thread> workers;
        for (int index = 0; index < thread_count; ++index) {
            workers.emplace_back(churn_heaps);
            workers.emplace_back(reuse_handles);
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
    }
    mlt_report();
    return mlt::test::finish();
}
