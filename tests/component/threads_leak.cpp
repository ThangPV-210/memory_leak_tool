#include <cstdlib>
#include <thread>
#include <vector>
#include "scenario.h"

constexpr int thread_count = 8;
constexpr int rounds_per_thread = 1'000'000;
constexpr int leak_interval = 1000;

void run_rounds(bool leaks) {
    for (int round = 0; round < rounds_per_thread; ++round) {
        void* block = std::malloc(24);
        if (leaks && round % leak_interval == 0) {
            mlt::test::keep(block);
        } else {
            std::free(block);
        }
    }
}

int main() {
    {
        std::vector<std::thread> workers;
        for (int index = 0; index < thread_count; ++index) {
            workers.emplace_back(run_rounds, index == 0);
        }
        for (std::thread& worker : workers) {
            worker.join();
        }
    }
    mlt_report();
    mlt::test::check_crt_leaks(rounds_per_thread / leak_interval, 24'000);
    return mlt::test::finish();
}
