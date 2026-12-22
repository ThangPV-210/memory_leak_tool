#include <new>

#include "scenario.h"

volatile int finished_levels = 0;

__declspec(noinline) void allocate_at_depth(int levels) {
    if (levels == 0) {
        mlt::test::keep(new (std::nothrow) char[40]);
    } else {
        allocate_at_depth(levels - 1);
    }
    // Keeps the call above from becoming a jump.
    finished_levels = finished_levels + 1;
}

int main() {
    // Deeper than any stack_depth.
    allocate_at_depth(80);
    mlt_report();
    return mlt::test::finish();
}
