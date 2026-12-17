#include <cstdlib>
#include "scenario.h"

int main() {
    auto* values = static_cast<int*>(std::calloc(25, sizeof(int)));
    bool is_zeroed = values != nullptr;
    for (int index = 0; is_zeroed && index < 25; ++index) {
        is_zeroed = values[index] == 0;
    }
    mlt::test::check(is_zeroed, "calloc returns zeroed memory");
    mlt::test::keep(values);
    std::free(std::calloc(3, 8));

    mlt_report();
    mlt::test::check_crt_leaks(1, 100);
    return mlt::test::finish();
}
