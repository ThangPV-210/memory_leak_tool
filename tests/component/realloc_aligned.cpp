#include <cstdlib>

#include "scenario.h"

int main() {
    // Many sizes, since old heap headers inside some blocks make them look like plain ones.
    void* block = nullptr;
    for (std::size_t size = 247; size >= 48; --size) {
        _aligned_free(block);
        block = _aligned_malloc(size, 64);
        mlt::test::keep(block);
        mlt::test::check(std::realloc(mlt::test::kept_block, 100) == nullptr, "realloc fails");
    }
    // The block must still be listed as alive.
    mlt_report();
    _aligned_free(block);
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
