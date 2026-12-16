#include <cstdlib>
#include "scenario.h"

int main() {
    void* block = std::malloc(8);
    block = std::realloc(block, 64);
    block = std::realloc(block, 48);
    mlt::test::keep(block);

    // realloc(nullptr, n) allocates; realloc(p, 0) frees and returns nullptr in the UCRT.
    void* scratch = std::realloc(nullptr, 24);
    mlt::test::check(scratch != nullptr, "realloc from nullptr");
    mlt::test::check(std::realloc(scratch, 0) == nullptr, "realloc to zero");

    mlt_report();
    mlt::test::check_crt_leaks(1, 48);
    return mlt::test::finish();
}
