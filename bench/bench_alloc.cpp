#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <thread>
#include <vector>

namespace {

constexpr std::size_t block_sizes[] = {16, 256, 4096};
constexpr unsigned thread_counts[] = {1, 2, 4, 8, 16};
constexpr std::size_t live_window = 64;
constexpr std::size_t repeat_count = 15;

struct Settings {
    std::uint64_t pairs_per_thread = 50'000;
    unsigned call_depth = 16;
};

struct AllocFunctions {
    void*(__cdecl* allocate)(std::size_t);
    void(__cdecl* release)(void*);
};

struct Spread {
    double lowest;
    double median;
    double highest;
};

// Each new block replaces the oldest of a small live window, so frees are not simple undo.
void run_pairs(const AllocFunctions& functions, std::size_t size, std::uint64_t pair_count) {
    void* window[live_window] = {};
    for (std::uint64_t pair = 0; pair < pair_count; ++pair) {
        void*& slot = window[pair % live_window];
        functions.release(slot);
        slot = functions.allocate(size);
        *static_cast<volatile char*>(slot) = 1;
    }
    for (void* block : window) {
        functions.release(block);
    }
}

// Adds real frames, so the capture walks as deep as it would in a real program.
__declspec(noinline) std::uint64_t run_at_depth(unsigned depth, const AllocFunctions& functions,
                                                std::size_t size, std::uint64_t pair_count) {
    if (depth <= 1) {
        run_pairs(functions, size, pair_count);
        return 1;
    }
    return run_at_depth(depth - 1, functions, size, pair_count) + 1;
}

// Wall time in ns of one alloc/free pair as each thread sees it.
double measure(const AllocFunctions& functions, std::size_t size, unsigned thread_count,
               const Settings& settings) {
    std::atomic<unsigned> ready_count{0};
    std::atomic<bool> started{false};
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < thread_count; ++index) {
        threads.emplace_back([&] {
            ++ready_count;
            while (!started) {
                YieldProcessor();
            }
            run_at_depth(settings.call_depth, functions, size, settings.pairs_per_thread);
        });
    }
    while (ready_count != thread_count) {
        YieldProcessor();
    }
    const auto begin = std::chrono::steady_clock::now();
    started = true;
    for (std::thread& thread : threads) {
        thread.join();
    }
    const std::chrono::duration<double, std::nano> elapsed =
        std::chrono::steady_clock::now() - begin;
    return elapsed.count() / static_cast<double>(settings.pairs_per_thread);
}

Spread spread_of(double (&samples)[repeat_count]) {
    std::sort(std::begin(samples), std::end(samples));
    return {samples[0], samples[repeat_count / 2], samples[repeat_count - 1]};
}

// Both sides run back to back in every round, so other load on the machine hits them alike.
void print_case(const AllocFunctions& plain, const AllocFunctions& tracked, std::size_t size,
                unsigned thread_count, const Settings& settings) {
    double plain_ns[repeat_count];
    double tracked_ns[repeat_count];
    double ratios[repeat_count];
    for (std::size_t round = 0; round < repeat_count; ++round) {
        plain_ns[round] = measure(plain, size, thread_count, settings);
        tracked_ns[round] = measure(tracked, size, thread_count, settings);
        ratios[round] = tracked_ns[round] / plain_ns[round];
    }
    const Spread ratio = spread_of(ratios);
    std::printf("| %zu B | %u | %.1f | %.1f | %.1fx | %.1fx to %.1fx |\n", size, thread_count,
                spread_of(plain_ns).median, spread_of(tracked_ns).median, ratio.median,
                ratio.lowest, ratio.highest);
}

}  // namespace

// Usage: bench_alloc [pairs_per_thread] [call_depth]; mlt options come from MLT_OPTIONS.
int main(int argc, char** argv) {
    Settings settings;
    if (argc > 1) {
        settings.pairs_per_thread = std::strtoull(argv[1], nullptr, 10);
    }
    if (argc > 2) {
        settings.call_depth = static_cast<unsigned>(std::strtoul(argv[2], nullptr, 10));
    }
    if (settings.pairs_per_thread == 0 || settings.call_depth == 0) {
        std::fprintf(stderr, "usage: bench_alloc [pairs_per_thread] [call_depth]\n");
        return 1;
    }
    // Taking the address reads the import table, which mlt patches when it loads.
    const AllocFunctions plain{&std::malloc, &std::free};
    if (LoadLibraryW(L"mlt.dll") == nullptr) {
        std::fprintf(stderr, "cannot load mlt.dll\n");
        return 1;
    }
    const AllocFunctions tracked{&std::malloc, &std::free};
    if (plain.allocate == tracked.allocate || plain.release == tracked.release) {
        std::fprintf(stderr, "mlt did not hook malloc and free\n");
        return 1;
    }

    std::printf("%llu pairs per thread, call depth %u, median of %zu rounds\n\n",
                settings.pairs_per_thread, settings.call_depth, repeat_count);
    std::printf("| Size | Threads | Without mlt (ns) | With mlt (ns) | Overhead | Range |\n");
    std::printf("|---:|---:|---:|---:|---:|---:|\n");
    for (const std::size_t size : block_sizes) {
        for (const unsigned thread_count : thread_counts) {
            print_case(plain, tracked, size, thread_count, settings);
        }
    }
    return 0;
}
