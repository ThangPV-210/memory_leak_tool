#include <cstdlib>
#include <initializer_list>

#include "scenario.h"

// Both paths reach the same call with the stack at the same depth, so only the frame above differs.
__declspec(noinline) void leak_block(std::size_t size) { mlt::test::keep(std::malloc(size)); }

template <int path>
__declspec(noinline) void run_path() {
    leak_block(16);
    // Keeps the linker from folding both copies into one.
    volatile int unique_value = path;
    static_cast<void>(unique_value);
}

int main() {
    void (*const paths[])() = {&run_path<1>, &run_path<2>};
    for (const int path : {0, 1, 0, 0, 1, 0, 1, 0}) {
        paths[path]();
    }
    mlt_report();
    mlt::test::check_crt_leaks(8, 128);
    return mlt::test::finish();
}
