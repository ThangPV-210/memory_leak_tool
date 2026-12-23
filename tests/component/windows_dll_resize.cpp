#include <malloc.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"
#include "windows_plugin.h"

namespace {

constexpr std::size_t huge_size = std::size_t{1} << 62;
// Its square wraps to zero.
constexpr std::size_t huge_count = std::size_t{1} << 32;

// The CRT may refuse a wrong size with a call to the invalid parameter handler.
void ignore_invalid_parameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned,
                              std::uintptr_t) {}

bool has_moved(const void* block, const void* moved) { return moved != nullptr && moved != block; }

// Not inlined, so each block is listed at its own line.
__declspec(noinline) void recalloc_blocks() {
    void* const moving = std::malloc(21);
    mlt::test::check(has_moved(moving, windows_recalloc(moving, 3, 100'000)), "_recalloc moves");
    void* const surviving = std::malloc(22);
    mlt::test::check(windows_recalloc(surviving, huge_count, huge_count) == nullptr,
                     "_recalloc fails");
    mlt::test::check(windows_recalloc(std::malloc(23), 0, 8) == nullptr, "_recalloc frees");
}

__declspec(noinline) void expand_blocks() {
    void* const shrinking = std::malloc(200);
    mlt::test::check(windows_expand(shrinking, 190) == shrinking, "_expand keeps the address");
    void* const surviving = std::malloc(32);
    mlt::test::check(windows_expand(surviving, huge_size) == nullptr, "_expand fails");
}

__declspec(noinline) void aligned_realloc_blocks() {
    void* const moving = _aligned_malloc(41, 64);
    mlt::test::check(has_moved(moving, windows_aligned_realloc(moving, 300'004, 64)),
                     "_aligned_realloc moves");
    void* const surviving = _aligned_malloc(42, 64);
    mlt::test::check(windows_aligned_realloc(surviving, huge_size, 64) == nullptr,
                     "_aligned_realloc fails");
    mlt::test::check(windows_aligned_realloc(_aligned_malloc(43, 64), 0, 64) == nullptr,
                     "_aligned_realloc frees");
}

__declspec(noinline) void realloc_dbg_blocks() {
    void* const moving = std::malloc(51);
    mlt::test::check(has_moved(moving, windows_realloc_dbg(moving, 300'005)), "_realloc_dbg moves");
    void* const surviving = std::malloc(52);
    mlt::test::check(windows_realloc_dbg(surviving, huge_size) == nullptr, "_realloc_dbg fails");
    mlt::test::check(windows_realloc_dbg(std::malloc(53), 0) == nullptr, "_realloc_dbg frees");
}

}  // namespace

// Resized blocks are left with their new size, and those whose resize failed with the old one.
int main() {
    _set_invalid_parameter_handler(&ignore_invalid_parameter);
    recalloc_blocks();
    expand_blocks();
    aligned_realloc_blocks();
    realloc_dbg_blocks();
    mlt_report();
    return mlt::test::finish();
}
