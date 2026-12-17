#include <cstdlib>
#include "scenario.h"

int main() {
    mlt::test::keep(std::malloc(64));
    mlt::test::keep(std::malloc(32));
    mlt::test::keep(std::malloc(16));
    mlt_report();
    mlt::test::check_crt_leaks(3, 112);
    return mlt::test::finish();
}
