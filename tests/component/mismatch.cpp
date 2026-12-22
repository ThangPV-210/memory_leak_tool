#include <cstdlib>

#include "scenario.h"

namespace {

struct alignas(32) WideBlock {
    unsigned char bytes[32];
};

// A destructor makes new[] store the element count in front of the array.
struct Handle {
    int id = 0;
    ~Handle() { id = -1; }
};

struct alignas(32) WideHandle {
    unsigned char bytes[32] = {};
    ~WideHandle() { bytes[0] = 1; }
};

// Hides the origin from the compiler, which would warn about the mismatches.
template <class T>
T* hidden(T* block) {
    mlt::test::keep(block);
    return static_cast<T*>(mlt::test::kept_block);
}

}  // namespace

int main() {
    delete hidden(new int[8]);
    delete[] hidden(new int(1));
    delete hidden(static_cast<int*>(std::malloc(24)));
    std::free(hidden(new int(2)));
    delete hidden(new Handle[3]);
    ::operator delete(hidden(new WideBlock));
    delete hidden(new WideHandle[2]);
    void* const kept = std::realloc(hidden(new char[40]), 80);
    std::free(kept);
    std::free(hidden(new WideBlock));
    std::free(hidden(_aligned_malloc(48, 64)));
    // mlt cannot tell which module calls through a pointer, but the cookie proves the mismatch.
    void (*volatile free_function)(void*) = &std::free;
    free_function(new Handle[2]);
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
