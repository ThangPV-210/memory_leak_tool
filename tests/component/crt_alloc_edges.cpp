#include <crtdbg.h>
#include <malloc.h>
#include <new.h>

#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

using mlt::test::check;

constexpr std::size_t huge_size = std::size_t{1} << 62;
// Its square wraps to zero.
constexpr std::size_t huge_count = std::size_t{1} << 32;

void* nested_blocks[4] = {};

void ignore_invalid_parameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned,
                              std::uintptr_t) {}

// With new mode 1 the CRT runs this inside its malloc, so these calls are nested hooks.
int resize_in_new_handler(std::size_t) {
    std::free(_recalloc(nested_blocks[0], 2, 100'000));
    _aligned_free(_aligned_realloc(nested_blocks[1], 200'000, 64));
    check(_aligned_realloc(nested_blocks[2], 0, 64) == nullptr, "a nested call frees");
    check(_expand(nested_blocks[3], 30) == nested_blocks[3], "a nested _expand shrinks");
    return 0;
}

}  // namespace

// Every call is valid or fails without freeing; only the blocks at the marked lines leak.
int main() {
    _set_invalid_parameter_handler(&ignore_invalid_parameter);
    // No dialog boxes in Debug.
    _CrtSetReportMode(_CRT_ASSERT, 0);
    _CrtSetReportMode(_CRT_ERROR, 0);

    void* const plain = std::malloc(31);  // leaks
    check(_recalloc(plain, huge_count, huge_count) == nullptr, "_recalloc fails");
    check(_expand(plain, huge_size) == nullptr, "_expand fails");
    void* const aligned = _aligned_malloc(32, 64);  // leaks
    check(_aligned_realloc(aligned, huge_size, 64) == nullptr, "_aligned_realloc fails");
    check(_aligned_recalloc(aligned, huge_count, huge_count, 64) == nullptr, "the product wraps");
    check(_aligned_offset_realloc(aligned, 100, 3, 0) == nullptr, "a bad alignment fails");

    check(_recalloc(std::malloc(10), 0, 8) == nullptr, "_recalloc frees");
    check(_aligned_realloc(_aligned_malloc(10, 64), 0, 64) == nullptr, "_aligned_realloc frees");
    check(_aligned_recalloc(_aligned_malloc(10, 64), 8, 0, 64) == nullptr, "a size of 0 frees");
    check(_expand(nullptr, 10) == nullptr, "_expand of null fails");
    check(_strdup(nullptr) == nullptr, "_strdup of null");

    char* value = nullptr;
    std::size_t count = 1;
    check(_dupenv_s(&value, &count, "MLT_NO_SUCH_VARIABLE") == 0, "a missing variable is no error");
    check(value == nullptr && count == 0, "a missing variable gives no block");
    check(_dupenv_s(nullptr, &count, "PATH") == EINVAL, "_dupenv_s without a buffer fails");

    // Still a block of new[] after _expand.
    char* const letters = new char[200];
    check(_expand(letters, 100) == letters, "_expand shrinks");
    delete[] letters;

#ifdef _DEBUG
    // Both forms come from _malloc_dbg.
    delete new (_NORMAL_BLOCK, __FILE__, __LINE__) int(1);
    delete[] new (_NORMAL_BLOCK, __FILE__, __LINE__) int[4];
    // The CRT's own leak list leaves this type out as well.
    mlt::test::keep(_malloc_dbg(50, _CRT_BLOCK, __FILE__, __LINE__));
    mlt::test::keep(_realloc_dbg(nullptr, 51, _CRT_BLOCK, __FILE__, __LINE__));
    mlt::test::keep(_strdup_dbg("text", _CRT_BLOCK, __FILE__, __LINE__));
#endif

    nested_blocks[0] = std::malloc(41);
    nested_blocks[1] = _aligned_malloc(42, 64);
    nested_blocks[2] = _aligned_malloc(43, 64);
    nested_blocks[3] = std::malloc(44);  // leaks
    _set_new_mode(1);
    _set_new_handler(&resize_in_new_handler);
    const volatile std::size_t size = SIZE_MAX / 2;
    check(std::malloc(size) == nullptr, "a huge malloc fails");
    _set_new_handler(nullptr);

    mlt_report();
    return mlt::test::finish();
}
