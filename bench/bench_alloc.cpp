#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t block_sizes[] = {16, 256, 4096};
constexpr unsigned thread_counts[] = {1, 2, 4, 8, 16};
constexpr std::size_t live_window = 64;
constexpr std::size_t repeat_count = 15;
constexpr int path_count = 256;
constexpr int path_depth = 14;
constexpr std::size_t pairs_per_path_call = 8;
constexpr std::size_t many_stacks_block_size = 16;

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

// Every path and depth is a function of its own, so the paths share almost no return address.
template <int path, int depth>
__declspec(noinline) int run_path(const AllocFunctions& functions, void** window,
                                  std::size_t size) {
    int calls = 0;
    if constexpr (depth <= 1) {
        for (std::size_t index = 0; index < pairs_per_path_call; ++index) {
            functions.release(window[index]);
            window[index] = functions.allocate(size);
            *static_cast<volatile char*>(window[index]) = 1;
        }
    } else {
        calls = run_path<path, depth - 1>(functions, window, size);
    }
    // Keeps the linker from folding the copies into one function.
    volatile int unique_value = path * path_depth + depth;
    return calls + unique_value;
}

using PathFn = int (*)(const AllocFunctions&, void**, std::size_t);

template <int... path>
PathFn path_at(int index, std::integer_sequence<int, path...>) {
    static constexpr PathFn paths[] = {&run_path<path, path_depth>...};
    return paths[index];
}

void run_many_paths(const AllocFunctions& functions, std::size_t size, std::uint64_t pair_count,
                    unsigned thread_index) {
    void* window[live_window] = {};
    for (std::uint64_t call = 0; call < pair_count / pairs_per_path_call; ++call) {
        // An odd step visits every path before it repeats one.
        const auto path = static_cast<int>((call * 37 + thread_index) % path_count);
        path_at(path, std::make_integer_sequence<int, path_count>{})(
            functions, window + call * pairs_per_path_call % live_window, size);
    }
    for (void* block : window) {
        functions.release(block);
    }
}

// Wall time in ns of one alloc/free pair as each thread sees it.
double measure(const AllocFunctions& functions, std::size_t size, unsigned thread_count,
               const Settings& settings, bool use_many_paths) {
    std::atomic<unsigned> ready_count{0};
    std::atomic<bool> started{false};
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < thread_count; ++index) {
        threads.emplace_back([&, index] {
            ++ready_count;
            while (!started) {
                YieldProcessor();
            }
            if (use_many_paths) {
                run_many_paths(functions, size, settings.pairs_per_thread, index);
            } else {
                run_at_depth(settings.call_depth, functions, size, settings.pairs_per_thread);
            }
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

// Both sides run back to back and take turns to go first, so other load hits them alike.
void print_case(const AllocFunctions& plain, const AllocFunctions& tracked, std::size_t size,
                unsigned thread_count, const Settings& settings, bool use_many_paths) {
    double plain_ns[repeat_count];
    double tracked_ns[repeat_count];
    double ratios[repeat_count];
    for (std::size_t round = 0; round < repeat_count; ++round) {
        const bool plain_first = round % 2 == 0;
        for (const bool is_plain : {plain_first, !plain_first}) {
            const AllocFunctions& functions = is_plain ? plain : tracked;
            (is_plain ? plain_ns : tracked_ns)[round] =
                measure(functions, size, thread_count, settings, use_many_paths);
        }
        ratios[round] = tracked_ns[round] / plain_ns[round];
    }
    const Spread ratio = spread_of(ratios);
    std::printf("| %zu B | %u | %.1f | %.1f | %.1fx | %.1fx to %.1fx |\n", size, thread_count,
                spread_of(plain_ns).median, spread_of(tracked_ns).median, ratio.median,
                ratio.lowest, ratio.highest);
}

void print_table_header(const char* title) {
    std::printf("%s\n\n", title);
    std::printf("| Size | Threads | Without mlt (ns) | With mlt (ns) | Overhead | Range |\n");
    std::printf("|---:|---:|---:|---:|---:|---:|\n");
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
    const HMODULE mlt = LoadLibraryW(L"mlt.dll");
    if (mlt == nullptr) {
        std::fprintf(stderr, "cannot load mlt.dll\n");
        return 1;
    }
    // What the mlt object of a linked exe calls; it lets mlt_watch follow the bench.
    using PrepareFn = void (*)();
    if (const auto prepare = reinterpret_cast<PrepareFn>(
            reinterpret_cast<void*>(GetProcAddress(mlt, "mlt_prepare_at_start")))) {
        prepare();
    }
    const AllocFunctions tracked{&std::malloc, &std::free};
    if (plain.allocate == tracked.allocate || plain.release == tracked.release) {
        std::fprintf(stderr, "mlt did not hook malloc and free\n");
        return 1;
    }

    std::printf("%llu pairs per thread, call depth %u, median of %zu rounds\n\n",
                settings.pairs_per_thread, settings.call_depth, repeat_count);
    print_table_header("One stack");
    for (const std::size_t size : block_sizes) {
        for (const unsigned thread_count : thread_counts) {
            print_case(plain, tracked, size, thread_count, settings, false);
        }
    }
    std::printf("\n");
    print_table_header("256 stacks through about 3,600 functions; call_depth does not apply");
    for (const unsigned thread_count : thread_counts) {
        print_case(plain, tracked, many_stacks_block_size, thread_count, settings, true);
    }
    return 0;
}
