#include "scenario.h"

static void delete_kept() { delete static_cast<int*>(mlt::test::kept_block); }

int main() {
    mlt::test::keep(new int(1));
    // The first call is valid, the next three are the same double free.
    for (int call = 0; call < 4; ++call) {
        delete_kept();
    }
    mlt_report();
    return mlt::test::finish();
}
