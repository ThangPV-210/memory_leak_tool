#include <crtdbg.h>
#include <malloc.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

template <class T>
T* hidden(T* block) {
    mlt::test::keep(block);
    return static_cast<T*>(mlt::test::kept_block);
}

}  // namespace

// The CRT cannot do any of these, so they must fail and leave a live block as it was.
int main() {
    // A call that reached the debug CRT would open a dialog box and wait.
    _CrtSetReportMode(_CRT_ASSERT, 0);
    _CrtSetReportMode(_CRT_ERROR, 0);
    void* const plain = std::malloc(400);
    mlt::test::check(_aligned_realloc(hidden(plain), 100, 64) == nullptr, "a plain block");
    std::free(plain);

    void* const aligned = _aligned_malloc(500, 64);
    mlt::test::check(_recalloc(hidden(aligned), 1, 100) == nullptr, "an aligned block");
    _aligned_free(aligned);

    void* const freed = std::malloc(600);
    std::free(freed);
    mlt::test::check(_recalloc(hidden(freed), 1, 100) == nullptr, "a freed block");

    // Valid blocks, but operator delete is not their release.
    char* const copy = _strdup("text");
    ::operator delete(hidden(copy));

    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
