#include <windows.h>

#include <thread>
#include <vector>

#include "scenario.h"

namespace {

constexpr int thread_count = 8;
constexpr int heaps_per_thread = 50;
constexpr int blocks_per_heap = 200;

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

}  // namespace

int main() {
    {
        std::vector<std::thread> workers;
        for (int index = 0; index < thread_count; ++index) {
            workers.emplace_back(churn_heaps);
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
    }
    mlt_report();
    return mlt::test::finish();
}
