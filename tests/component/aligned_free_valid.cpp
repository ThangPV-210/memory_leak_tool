#include <malloc.h>

#include <cstddef>

#include "aligned_base.h"
#include "scenario.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void* plugin_early_block();
extern "C" __declspec(dllimport) void* plugin_early_offset_block();

namespace {

constexpr std::size_t block_size = 300;
constexpr int round_count = 200;

void check_free(void* block, const char* what) {
    void* const base = mlt::test::aligned_base(block);
    mlt::test::check(mlt::test::is_live_base(base), "the block is live");
    _aligned_free(block);
    mlt::test::check(!mlt::test::is_live_base(base), what);
}

// mlt remembers that address as freed, and the next block often gets the same memory.
void free_tracked_block() {
    void* const block = _aligned_malloc(block_size, 64);
    mlt::test::keep(block);
    _aligned_free(block);
}

}  // namespace

// Valid calls for blocks that mlt has no record of, and for blocks with an offset.
int main() {
    void* const early_block = plugin_early_block();
    void* const early_offset_block = plugin_early_offset_block();
    // Clean, as mlt knows neither of them.
    mlt_report();
    check_free(early_block, "a block from before mlt.dll");
    check_free(early_offset_block, "an offset block from before mlt.dll");
    for (int round = 0; round < round_count; ++round) {
        free_tracked_block();
        check_free(windows_aligned_realloc(nullptr, block_size, 64), "a block of a Windows DLL");
        free_tracked_block();
        check_free(windows_aligned_offset_realloc(nullptr, block_size, 64, 20),
                   "an offset block of a Windows DLL");
        check_free(_aligned_offset_malloc(block_size, 64, 20), "an offset block");
    }
    mlt_report();
    return mlt::test::finish();
}
