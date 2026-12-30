#include <malloc.h>

#include <cstddef>
#include <cstdint>

#include "aligned_base.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void* plugin_aligned_malloc(std::size_t size);
extern "C" __declspec(dllimport) void* plugin_aligned_offset_malloc(std::size_t size);

namespace {

constexpr std::size_t block_size = 300;
constexpr int round_count = 200;
constexpr int block_count = 40;

using AllocateFn = void* (*)(std::size_t size);

// Both release CRTs use the process heap, so the exe can free the block of the /MT DLL.
void check_free(AllocateFn allocate, const char* what) {
    void* const own_block = _aligned_malloc(block_size, 64);
    mlt::test::keep(own_block);
    // The block of the DLL often gets this memory, and mlt remembers the address as freed.
    _aligned_free(own_block);
    void* const block = allocate(block_size);
    void* const base = mlt::test::aligned_base(block);
    _aligned_free(block);
    mlt::test::check(!mlt::test::is_live_base(base), what);
}

// All blocks live at once, so no later block takes the place of a record that stayed behind.
void release_many() {
    void* blocks[block_count];
    for (void*& block : blocks) {
        block = plugin_aligned_malloc(block_size);
    }
    for (int index = 0; index < block_count; ++index) {
        void* block = blocks[index];
        if (index % 2 != 0) {
            block = _aligned_realloc(block, block_size * 2, 64);
            mlt::test::check(block != nullptr, "resize a block of the /MT DLL");
        }
        _aligned_free(block);
    }
}

// The only leak: a resize that fails leaves the block alive.
void leak_after_failed_resize() {
    void* const block = plugin_aligned_malloc(block_size);
    mlt::test::keep(block);
    mlt::test::check(_aligned_realloc(block, SIZE_MAX / 2, 64) == nullptr, "the resize fails");
}

}  // namespace

int main() {
    for (int round = 0; round < round_count; ++round) {
        check_free(&plugin_aligned_malloc, "a block of the /MT DLL");
        check_free(&plugin_aligned_offset_malloc, "an offset block of the /MT DLL");
    }
    release_many();
    leak_after_failed_resize();
    return mlt::test::finish();
}
