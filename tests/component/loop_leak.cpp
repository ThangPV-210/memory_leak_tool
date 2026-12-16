#include "scenario.h"

int main() {
    for (int iteration = 0; iteration < 10; ++iteration) {
        int* values = new int[4];
        if (iteration % 2 == 0) {
            delete[] values;
        } else {
            mlt::test::keep(values);
        }
    }
    mlt_report();
    mlt::test::check_crt_leaks(5, 80);
    return mlt::test::finish();
}
