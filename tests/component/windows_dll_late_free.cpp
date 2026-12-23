#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "fixed_heap.h"
#include "late_user.h"
#include "scenario.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr std::size_t huge_size = std::size_t{1} << 62;
constexpr std::size_t reused_size = 200'000;

void* crt_blocks[2] = {};
void* aligned_block = nullptr;
void* moving_block = nullptr;
void* shrinking_block = nullptr;
void* unmovable_block = nullptr;
void* reused_blocks[16] = {};
HANDLE heap = nullptr;
void* heap_block = nullptr;
void* moving_heap_block = nullptr;
FixedHeapMemory heap_memory;
HANDLE dying_heap = nullptr;

// Not inlined, so each block is listed at its own line.
__declspec(noinline) void allocate_blocks() {
    crt_blocks[0] = std::malloc(41);
    crt_blocks[1] = std::malloc(42);
    aligned_block = _aligned_malloc(43, 64);
    moving_block = std::malloc(44);
    shrinking_block = std::malloc(100);
    unmovable_block = std::malloc(46);
    for (void*& block : reused_blocks) {
        block = std::malloc(reused_size);
    }
    heap = HeapCreate(0, 0, 0);
    heap_block = HeapAlloc(heap, 0, 47);
    moving_heap_block = HeapAlloc(heap, 0, 48);
    dying_heap = heap_memory.create_heap();
    mlt::test::keep(HeapAlloc(dying_heap, 0, 49));
}

// Leaks its block, so losing the record would hide a real leak.
__declspec(noinline) void leak_at_old_address() {
    void* blocks[100] = {};
    bool found = false;
    for (void*& block : blocks) {
        block = std::malloc(reused_size);
        if (std::find(std::begin(reused_blocks), std::end(reused_blocks), block) !=
            std::end(reused_blocks)) {
            block = nullptr;
            found = true;
            break;
        }
    }
    for (void* const block : blocks) {
        std::free(block);
    }
    mlt::test::check(found, "malloc reuses the address");
}

// The new heap must not get the number of the old one, or its own HeapDestroy finds no records.
void reuse_heap_address() {
    const HANDLE new_heap = heap_memory.create_heap();
    mlt::test::keep(HeapAlloc(new_heap, 0, 50));
    mlt::test::check(HeapDestroy(new_heap) != FALSE, "HeapDestroy");
}

}  // namespace

void run_on_other_thread() {
    windows_free(crt_blocks[0]);
    mlt::test::check(windows_realloc(crt_blocks[1], 0) == nullptr, "realloc frees");
    windows_aligned_free(aligned_block);
    void* const moved = windows_realloc(moving_block, 300'000);
    mlt::test::check(moved != nullptr && moved != moving_block, "realloc moves the block");
    mlt::test::check(windows_realloc(shrinking_block, 45) == shrinking_block, "realloc shrinks");
    mlt::test::check(windows_realloc(unmovable_block, huge_size) == nullptr, "realloc fails");
    for (void* const block : reused_blocks) {
        windows_free(block);
    }
    windows_heap_free(heap, heap_block);
    void* const heap_moved = windows_heap_realloc(heap, 0, moving_heap_block, 300'001);
    mlt::test::check(heap_moved != nullptr && heap_moved != moving_heap_block, "HeapReAlloc moves");
    windows_heap_destroy(dying_heap);
    // Refused by Windows, so it must not drop the records of the process heap.
    windows_heap_destroy(GetProcessHeap());
}

void run_on_exiting_thread() {
    reuse_heap_address();
    leak_at_old_address();
}

int main() {
    plugin_leak_block();
    allocate_blocks();
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 51));
    start_late_thread();
    return mlt::test::finish();
}
