#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#include <mlt/mlt.h>

// Usage: leak|cache MILLISECONDS EXIT_CODE. A program for mlt_watch with 200 ms between scans.
namespace {

constexpr DWORD pause_ms = 10;
// The first two scans come later, so the cache grows in at most two of the scans that count.
constexpr ULONGLONG cache_fill_ms = 500;

void* volatile last_block = nullptr;

__declspec(noinline) void leak_block() { last_block = std::malloc(32); }

__declspec(noinline) void fill_cache(std::vector<void*>& cache) {
    cache.push_back(std::malloc(64));
}

// Each round frees what it allocates, so the count stays the same.
__declspec(noinline) void make_steady_blocks(void* (&blocks)[16]) {
    for (void*& block : blocks) {
        std::free(block);
        block = std::malloc(128);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        return 1;
    }
    const bool leaks = std::strcmp(argv[1], "leak") == 0;
    const ULONGLONG duration_ms = std::strtoull(argv[2], nullptr, 10);
    std::vector<void*> cache;
    void* steady_blocks[16] = {};
    const ULONGLONG start = GetTickCount64();
    ULONGLONG elapsed_ms = 0;
    while ((elapsed_ms = GetTickCount64() - start) < duration_ms) {
        if (leaks) {
            leak_block();
        }
        if (elapsed_ms < cache_fill_ms) {
            fill_cache(cache);
        }
        make_steady_blocks(steady_blocks);
        Sleep(pause_ms);
    }
    for (void* const block : cache) {
        std::free(block);
    }
    for (void* const block : steady_blocks) {
        std::free(block);
    }
    return std::atoi(argv[3]);
}
