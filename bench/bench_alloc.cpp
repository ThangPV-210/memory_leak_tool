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
constexpr std::size_t case_count = std::size(block_sizes) * std::size(thread_counts);
constexpr std::size_t live_window = 64;
constexpr int repeat_count = 5;

struct Settings {
    std::uint64_t pairs_per_thread = 200'000;
    unsigned call_depth = 16;
};

// Each new block replaces the oldest of a small live window, so frees are not simple undo.
void run_pairs(std::size_t size, std::uint64_t pair_count) {
    void* window[live_window] = {};
    for (std::uint64_t pair = 0; pair < pair_count; ++pair) {
        void*& slot = window[pair % live_window];
        std::free(slot);
        slot = std::malloc(size);
        *static_cast<volatile char*>(slot) = 1;
    }
    for (void* block : window) {
        std::free(block);
    }
}

// Adds real frames, so the capture walks as deep as it would in a real program.
__declspec(noinline) std::uint64_t run_at_depth(unsigned depth, std::size_t size,
                                                std::uint64_t pair_count) {
    if (depth <= 1) {
        run_pairs(size, pair_count);
        return 1;
    }
    return run_at_depth(depth - 1, size, pair_count) + 1;
}

// Wall time of one alloc/free pair as each thread sees it.
double measure_once(std::size_t size, unsigned thread_count, const Settings& settings) {
    std::atomic<unsigned> ready_count{0};
    std::atomic<bool> started{false};
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < thread_count; ++index) {
        threads.emplace_back([&] {
            ++ready_count;
            while (!started) {
                YieldProcessor();
            }
            run_at_depth(settings.call_depth, size, settings.pairs_per_thread);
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

// The fastest run is the one least disturbed by other processes.
void measure_all(const Settings& settings, double (&results)[case_count]) {
    std::size_t case_index = 0;
    for (const std::size_t size : block_sizes) {
        for (const unsigned thread_count : thread_counts) {
            double best = measure_once(size, thread_count, settings);
            for (int repeat = 1; repeat < repeat_count; ++repeat) {
                best = std::min(best, measure_once(size, thread_count, settings));
            }
            results[case_index++] = best;
        }
    }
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
    double plain_ns[case_count];
    double tracked_ns[case_count];
    measure_all(settings, plain_ns);
    if (LoadLibraryW(L"mlt.dll") == nullptr) {
        std::fprintf(stderr, "cannot load mlt.dll\n");
        return 1;
    }
    measure_all(settings, tracked_ns);

    std::printf("%llu pairs per thread, call depth %u\n\n", settings.pairs_per_thread,
                settings.call_depth);
    std::printf("| Size | Threads | Without mlt (ns) | With mlt (ns) | Overhead |\n");
    std::printf("|---:|---:|---:|---:|---:|\n");
    std::size_t case_index = 0;
    for (const std::size_t size : block_sizes) {
        for (const unsigned thread_count : thread_counts) {
            const double plain = plain_ns[case_index];
            const double tracked = tracked_ns[case_index];
            std::printf("| %zu B | %u | %.1f | %.1f | %.1fx |\n", size, thread_count, plain,
                        tracked, tracked / plain);
            ++case_index;
        }
    }
    return 0;
}
