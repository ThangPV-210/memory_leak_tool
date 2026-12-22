#include "scenario.h"

static __declspec(noinline) void leak_numbers() {
    mlt::test::keep(new int[7]);
    mlt::test::keep(nullptr);
}

int main() {
    leak_numbers();
    mlt::test::keep(new int(3));
    delete static_cast<int*>(mlt::test::kept_block);
    delete static_cast<int*>(mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
