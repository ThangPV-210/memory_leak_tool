#include <cstdlib>
#include <cstring>

#include "scenario.h"

int main() {
    std::free(_strdup("text"));
    ::operator delete(_strdup("text"));
    _aligned_free(_aligned_realloc(nullptr, 100, 64));
    _aligned_free(_aligned_offset_malloc(100, 32, 4));
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
