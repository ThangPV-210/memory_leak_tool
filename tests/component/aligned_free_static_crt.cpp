#include <malloc.h>

#include <cstddef>

#include "aligned_base.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void* plugin_aligned_malloc(std::size_t size);
extern "C" __declspec(dllimport) void* plugin_aligned_offset_malloc(std::size_t size);

namespace {

constexpr std::size_t block_size = 300;
constexpr int round_count = 200;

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

}  // namespace

int main() {
    for (int round = 0; round < round_count; ++round) {
        check_free(&plugin_aligned_malloc, "a block of the /MT DLL");
        check_free(&plugin_aligned_offset_malloc, "an offset block of the /MT DLL");
    }
    return mlt::test::finish();
}
