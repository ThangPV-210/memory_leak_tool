#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <new>

#include "scenario.h"

// With new mode 1 the handler runs, and throws, inside the malloc called by mlt.dll.
int main() {
    const volatile std::size_t huge = SIZE_MAX / 2;
    std::set_new_handler([] { throw std::bad_alloc(); });
    _set_new_mode(1);
    bool caught = false;
    try {
        mlt::test::keep(::operator new(huge));
    } catch (const std::bad_alloc&) {
        caught = true;
    }
    mlt::test::check(caught, "the exception reaches the caller");
    mlt::test::keep(std::malloc(77));
    mlt_report();
    return mlt::test::finish();
}
