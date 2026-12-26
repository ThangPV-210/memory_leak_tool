#include <cstdlib>
#include <cstring>

#include "scenario.h"
#include "unhooked_crt.h"

int main() {
    std::free(mlt::test::unseen_strdup("text"));
    ::operator delete(mlt::test::unseen_strdup("text"));
    _aligned_free(mlt::test::unseen_aligned_realloc(nullptr, 100, 64));
    _aligned_free(mlt::test::unseen_aligned_offset_malloc(100, 32, 4));
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
