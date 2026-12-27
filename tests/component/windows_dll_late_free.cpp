#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "fixed_heap.h"
#include "late_user.h"
#include "scenario.h"
#include "unhooked_crt.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr std::size_t huge_size = std::size_t{1} << 62;
constexpr std::size_t reused_size = 200'000;
constexpr int max_copy_count = 100;

void* crt_blocks[2] = {};
void* aligned_block = nullptr;
void* moving_block = nullptr;
void* shrinking_block = nullptr;
void* unmovable_block = nullptr;
void* reused_blocks[16] = {};
char* freed_arrays[16] = {};
char text[reused_size] = {};
HANDLE heap = nullptr;
void* heap_block = nullptr;
void* moving_heap_block = nullptr;
FixedHeapMemory heap_memory;
HANDLE reused_heap = nullptr;
HANDLE dying_heap = nullptr;

// Not inlined, so each block is listed at its own line.
__declspec(noinline) void allocate_blocks() {
    crt_blocks[0] = std::malloc(41);
    crt_blocks[1] = std::malloc(42);
    aligned_block = _aligned_malloc(43, 64);
    moving_block = std::malloc(44);
    shrinking_block = std::malloc(20'000);  // Large blocks always shrink in place.
    unmovable_block = std::malloc(46);
    for (void*& block : reused_blocks) {
        block = std::malloc(reused_size);
    }
    heap = HeapCreate(0, 0, 0);
    heap_block = HeapAlloc(heap, 0, 47);
    moving_heap_block = HeapAlloc(heap, 0, 48);
    reused_heap = heap_memory.create_heap();
    mlt::test::keep(HeapAlloc(reused_heap, 0, 49));
    dying_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(dying_heap, 0, 52));
    for (char*& freed_array : freed_arrays) {
        freed_array = new char[reused_size];
    }
    std::memset(text, 'a', reused_size - 1);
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

DWORD WINAPI destroy_heaps(void*) {
    windows_heap_destroy(reused_heap);
    windows_heap_destroy(dying_heap);
    return 0;
}

DWORD WINAPI free_arrays(void*) {
    for (char* const freed_array : freed_arrays) {
        windows_free(freed_array);
    }
    return 0;
}

void run_on_new_thread(LPTHREAD_START_ROUTINE run) {
    WaitForSingleObject(CreateThread(nullptr, 0, run, nullptr, 0, nullptr), INFINITE);
}

// mlt does not see this _strdup, so the free must not find the record of the array.
void free_copy_at_old_address() {
    char* copy = nullptr;
    bool found = false;
    for (int count = 0; count < max_copy_count && !found; ++count) {
        copy = mlt::test::unseen_strdup(text);
        found = std::find(std::begin(freed_arrays), std::end(freed_arrays), copy) !=
                std::end(freed_arrays);
    }
    mlt::test::check(_expand(copy, 150'000) == copy, "_expand shrinks");
    std::free(copy);
    mlt::test::check(found, "_strdup reuses the address of an array");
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
    // Refused by Windows, so it must not drop the records of the process heap.
    windows_heap_destroy(GetProcessHeap());
}

void run_on_exiting_thread() {
    leak_at_old_address();
    run_on_new_thread(&destroy_heaps);
    reuse_heap_address();
    run_on_new_thread(&free_arrays);
    free_copy_at_old_address();
}

int main() {
    plugin_leak_block();
    allocate_blocks();
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 51));
    start_late_thread();
    return mlt::test::finish();
}
