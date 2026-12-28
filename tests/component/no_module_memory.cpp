#include <cstdlib>

#include "scenario.h"

// This mlt.dll finds no memory for its module list, so it must leave the program alone.
int main() {
    mlt::test::keep(std::malloc(32));
    mlt_report();
    constexpr int own_exit_code = 3;
    return mlt::test::finish() == 0 ? own_exit_code : 1;
}
