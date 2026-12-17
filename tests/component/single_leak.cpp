#include <cstdlib>
#include "scenario.h"

int main() {
    mlt::test::keep(std::malloc(32));
    mlt_report();
    mlt::test::check_crt_leaks(1, 32);
    return mlt::test::finish();
}
