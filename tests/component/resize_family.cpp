#include <crtdbg.h>
#include <malloc.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"

namespace {

constexpr std::size_t huge_size = std::size_t{1} << 62;
// Its square wraps to zero.
constexpr std::size_t huge_count = std::size_t{1} << 32;

// Stops a tail call, which would hide the line of the caller.
void* kept(void* block) {
    mlt::test::keep(block);
    return block;
}

struct Resizer {
    bool aligned;
    void* (*resize)(void* block, std::size_t size);
};

// Each one has its own line in the report. The release CRT has the _dbg names as macros.
Resizer resizers[] = {
    {false, [](void* block, std::size_t size) { return kept(std::realloc(block, size)); }},
    {false, [](void* block, std::size_t size) { return kept(_recalloc(block, 1, size)); }},
    {false,
     [](void* block, std::size_t size) {
         return kept(_realloc_dbg(block, size, _NORMAL_BLOCK, nullptr, 0));
     }},
    {false,
     [](void* block, std::size_t size) {
         return kept(_recalloc_dbg(block, 1, size, _NORMAL_BLOCK, nullptr, 0));
     }},
    {true, [](void* block, std::size_t size) { return kept(_aligned_realloc(block, size, 64)); }},
    {true,
     [](void* block, std::size_t size) { return kept(_aligned_recalloc(block, 1, size, 64)); }},
    {true, [](void* block,
              std::size_t size) { return kept(_aligned_offset_realloc(block, size, 64, 8)); }},
    {true, [](void* block,
              std::size_t size) { return kept(_aligned_offset_recalloc(block, 1, size, 64, 8)); }},
    {true,
     [](void* block, std::size_t size) {
         return kept(_aligned_realloc_dbg(block, size, 64, nullptr, 0));
     }},
    {true,
     [](void* block, std::size_t size) {
         return kept(_aligned_recalloc_dbg(block, 1, size, 64, nullptr, 0));
     }},
    {true,
     [](void* block, std::size_t size) {
         return kept(_aligned_offset_realloc_dbg(block, size, 64, 8, nullptr, 0));
     }},
    {true,
     [](void* block, std::size_t size) {
         return kept(_aligned_offset_recalloc_dbg(block, 1, size, 64, 8, nullptr, 0));
     }},
};

// The CRT may refuse a wrong size with a call to the invalid parameter handler.
void ignore_invalid_parameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned,
                              std::uintptr_t) {}

__declspec(noinline) void* allocate(bool aligned, std::size_t size) {
    return kept(aligned ? _aligned_malloc(size, 64) : std::malloc(size));
}

void release(bool aligned, void* block, bool through_dbg) {
    if (!aligned) {
        std::free(block);
    } else if (through_dbg) {
        _aligned_free_dbg(block);
    } else {
        _aligned_free(block);
    }
}

// Every record that stays behind is a false leak.
void resize_and_free(const Resizer& resizer) {
    for (std::size_t round = 0; round < 2000; ++round) {
        void* const block = allocate(resizer.aligned, 16 + round % 64);
        void* const moved = resizer.resize(block, 100 + round % 700);
        release(resizer.aligned, moved, round % 2 == 0);
    }
    release(resizer.aligned, resizer.resize(nullptr, 64), false);
}

__declspec(noinline) void leak_resized(const Resizer& resizer, std::size_t size) {
    mlt::test::check(resizer.resize(allocate(resizer.aligned, 20), size) != nullptr, "moves");
}

// A failed resize leaves its block alive, and size zero frees it.
__declspec(noinline) void fail_and_empty(const Resizer& resizer) {
    void* const surviving = allocate(resizer.aligned, 24);
    mlt::test::check(resizer.resize(surviving, huge_size) == nullptr, "a huge resize fails");
    mlt::test::check(resizer.resize(allocate(resizer.aligned, 25), 0) == nullptr, "size 0 frees");
}

__declspec(noinline) void wrap_counts() {
    void* const plain = std::malloc(26);
    mlt::test::check(_recalloc(plain, huge_count, huge_count) == nullptr, "_recalloc fails");
    void* const aligned = _aligned_malloc(27, 64);
    mlt::test::check(_aligned_recalloc(aligned, huge_count, huge_count, 64) == nullptr,
                     "_aligned_recalloc fails");
}

__declspec(noinline) void expand_blocks() {
    void* const shrinking = std::malloc(200);
    mlt::test::check(_expand(shrinking, 190) == shrinking, "_expand keeps the address");
    void* const shrinking_dbg = std::malloc(180);
    mlt::test::check(_expand_dbg(shrinking_dbg, 170, _NORMAL_BLOCK, nullptr, 0) == shrinking_dbg,
                     "_expand_dbg keeps the address");
    void* const surviving = std::malloc(32);
    mlt::test::check(_expand(surviving, huge_size) == nullptr, "_expand fails");
    void* const emptied = std::malloc(33);
    mlt::test::check(_expand(emptied, 0) == emptied, "_expand to size 0 frees nothing");
    std::free(emptied);
}

__declspec(noinline) void allocate_with_offset() {
    mlt::test::keep(_aligned_offset_malloc(150, 64, 8));
    _aligned_free(_aligned_offset_malloc(151, 64, 8));
}

}  // namespace

// Resized blocks are left with their new size, and those whose resize failed with the old one.
int main() {
    _set_invalid_parameter_handler(&ignore_invalid_parameter);
    std::size_t leaked_size = 300'000;
    for (const Resizer& resizer : resizers) {
        resize_and_free(resizer);
        leak_resized(resizer, leaked_size);
        leaked_size -= 1000;
        fail_and_empty(resizer);
    }
    wrap_counts();
    expand_blocks();
    allocate_with_offset();
    mlt_report();
    return mlt::test::finish();
}
