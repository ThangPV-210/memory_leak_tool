#include <new.h>

#include <cstdlib>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

constexpr std::size_t huge_size = std::size_t{1} << 62;
constexpr std::size_t large_size = 300'000;

void* block_for_handler = nullptr;

int free_in_windows_dll(std::size_t) {
    windows_free(block_for_handler);
    return 0;
}

// Not inlined, so each block is listed at its own line.
__declspec(noinline) void resize_crt_blocks() {
    void* const moving = std::malloc(24);
    void* const moved = windows_realloc(moving, large_size);
    mlt::test::check(moved != nullptr && moved != moving, "realloc moves the block");
    void* const shrinking = std::malloc(100);
    mlt::test::check(windows_realloc(shrinking, 90) == shrinking, "realloc keeps the address");
    mlt::test::check(windows_realloc(std::malloc(80), huge_size) == nullptr, "realloc fails");
    mlt::test::check(windows_realloc(std::malloc(70), 0) == nullptr, "realloc frees");
    mlt::test::keep(windows_realloc(windows_malloc(60), 61));
}

bool raises_in_realloc(HANDLE heap, void* block) {
    __try {
        windows_heap_realloc(heap, HEAP_GENERATE_EXCEPTIONS, block, huge_size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
    return false;
}

__declspec(noinline) void resize_heap_blocks(HANDLE heap) {
    void* const moving = HeapAlloc(heap, 0, 24);
    void* const moved = windows_heap_realloc(heap, 0, moving, large_size + 1);
    mlt::test::check(moved != nullptr && moved != moving, "HeapReAlloc moves the block");
    void* const shrinking = HeapAlloc(heap, 0, 100);
    mlt::test::check(
        windows_heap_realloc(heap, HEAP_REALLOC_IN_PLACE_ONLY, shrinking, 91) == shrinking,
        "HeapReAlloc keeps the address");
    void* const surviving = HeapAlloc(heap, 0, 81);
    mlt::test::check(windows_heap_realloc(heap, 0, surviving, huge_size) == nullptr,
                     "HeapReAlloc fails");
    mlt::test::check(raises_in_realloc(heap, surviving), "HeapReAlloc raises");
    mlt::test::keep(windows_heap_realloc(heap, 0, windows_heap_alloc(heap, 62), 63));
}

void free_everywhere(HANDLE heap) {
    windows_free(std::malloc(40));
    windows_free_dbg(std::malloc(41));
    windows_aligned_free(_aligned_malloc(42, 64));
    mlt::test::check(windows_heap_free(heap, HeapAlloc(heap, 0, 43)) != FALSE, "HeapFree");
    const HANDLE short_heap = HeapCreate(0, 0, 0);
    mlt::test::keep(HeapAlloc(short_heap, 0, 44));
    mlt::test::check(windows_heap_destroy(short_heap) != FALSE, "HeapDestroy");
    // A wrong pair, but mlt does not judge the calls of a Windows DLL.
    windows_free(new int(45));
    windows_free(nullptr);
}

// The address mlt just saw freed belongs to a new block by the time the DLL frees it.
void free_reused_address() {
    void* const old_block = std::malloc(large_size);
    std::free(old_block);
    void* const new_block = std::malloc(large_size);
    mlt::test::check(new_block == old_block, "malloc reuses the address");
    windows_free(new_block);
}

// The CRT calls the handler inside the malloc that mlt hooked.
void free_inside_malloc() {
    block_for_handler = std::malloc(46);
    _set_new_mode(1);
    _set_new_handler(&free_in_windows_dll);
    mlt::test::check(std::malloc(huge_size) == nullptr, "malloc fails");
    _set_new_handler(nullptr);
    _set_new_mode(0);
}

#ifdef _DEBUG
int free_in_free_hook(int alloc_type, void*, std::size_t, int block_type, long,
                      const unsigned char*, int) {
    if (alloc_type == _HOOK_FREE && block_type != _CRT_BLOCK && block_for_handler != nullptr) {
        void* const block = block_for_handler;
        block_for_handler = nullptr;
        windows_free(block);
    }
    return 1;
}

// Another block than the one the outer free releases.
void free_inside_free() {
    block_for_handler = std::malloc(49);
    void* const outer_block = std::malloc(50);
    _CrtSetAllocHook(&free_in_free_hook);
    std::free(outer_block);
    _CrtSetAllocHook(nullptr);
    mlt::test::check(block_for_handler == nullptr, "free hook ran");
}
#endif

}  // namespace

// Only the resized blocks and those whose resize failed are left, under their first stack.
int main() {
    const HANDLE heap = HeapCreate(0, 0, 0);
    resize_crt_blocks();
    resize_heap_blocks(heap);
    free_everywhere(heap);
    free_reused_address();
    free_inside_malloc();
#ifdef _DEBUG
    free_inside_free();
#endif
    mlt::test::keep(windows_malloc(47));
    mlt::test::keep(windows_heap_alloc(heap, 48));
    mlt_report();
    return mlt::test::finish();
}
