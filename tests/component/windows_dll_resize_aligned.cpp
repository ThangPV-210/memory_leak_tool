#include <malloc.h>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

constexpr std::size_t alignment = 64;
constexpr std::size_t offset = 8;

}  // namespace

// The resizing functions that few DLLs use. Three blocks stay, with their new sizes.
int main() {
    mlt::test::keep(
        windows_aligned_recalloc(_aligned_malloc(41, alignment), 3, 100'000, alignment));
    mlt::test::keep(windows_aligned_offset_realloc(_aligned_offset_malloc(42, alignment, offset),
                                                   300'001, alignment, offset));
    mlt::test::keep(windows_aligned_offset_recalloc(_aligned_offset_malloc(43, alignment, offset),
                                                    2, 150'001, alignment, offset));
    windows_aligned_recalloc(_aligned_malloc(44, alignment), 0, 8, alignment);
    windows_aligned_offset_realloc(_aligned_offset_malloc(45, alignment, offset), 0, alignment,
                                   offset);
    windows_aligned_offset_recalloc(_aligned_offset_malloc(46, alignment, offset), 0, 8, alignment,
                                    offset);
    return mlt::test::finish();
}
