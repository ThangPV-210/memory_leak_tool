#include <cstdlib>

#include "scenario.h"

int main() {
    int* const number = new int(7);
    mlt::test::keep(number);
    delete number;
    delete static_cast<int*>(mlt::test::kept_block);

    void* const block = std::malloc(48);
    mlt::test::keep(block);
    std::free(block);
    std::free(mlt::test::kept_block);

    void* const aligned = _aligned_malloc(64, 64);
    mlt::test::keep(aligned);
    _aligned_free(aligned);
    _aligned_free(mlt::test::kept_block);

    void* const resized = std::malloc(56);
    mlt::test::keep(resized);
    std::free(resized);
    mlt::test::check(std::realloc(mlt::test::kept_block, 100) == nullptr, "realloc after free");

    // The heap must still work after the skipped frees.
    for (int size = 1; size < 2000; ++size) {
        std::free(std::malloc(static_cast<std::size_t>(size)));
    }
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
