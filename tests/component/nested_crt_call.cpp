#include <new.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"

namespace {

// With new mode 1 the CRT runs this inside its malloc, so the malloc here is a nested hook call.
int allocate_in_new_handler(std::size_t) {
    mlt::test::keep(std::malloc(48));
    return 0;
}

}  // namespace

int main() {
    _set_new_mode(1);
    _set_new_handler(&allocate_in_new_handler);
    mlt::test::check(std::malloc(SIZE_MAX / 2) == nullptr, "huge malloc fails");
    _set_new_handler(nullptr);
    mlt::test::keep(std::malloc(32));
    mlt_report();
    return mlt::test::finish();
}
