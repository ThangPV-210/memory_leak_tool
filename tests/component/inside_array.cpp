#include <cstdlib>

#include "scenario.h"

namespace {

// A destructor makes new[] store the element count in front of the array.
struct Handle {
    long long id = 0;
    ~Handle() { id = -1; }
};

template <class T>
T* hidden(void* address) {
    mlt::test::keep(address);
    return static_cast<T*>(mlt::test::kept_block);
}

}  // namespace

int main() {
    // The first element looks like the count of an array that starts at the second one.
    long long* const ones = new long long[8]{1, 1, 1, 1, 1, 1, 1, 1};
    delete[] hidden<long long>(ones + 1);
    // Five elements do not fill the remaining 56 bytes, so this is no array start either.
    long long* const fives = new long long[8]{5, 5, 5, 5, 5, 5, 5, 5};
    delete hidden<long long>(fives + 1);
    long long* const zeros = new long long[8]{};
    delete hidden<long long>(zeros + 1);
    // Without the destructor delete[] gets the first element instead of the block.
    Handle* const handles = new Handle[4];
    delete[] hidden<char>(handles);
    mlt_report();
    mlt::test::check(ones[7] == 1 && fives[7] == 5 && zeros[7] == 0, "arrays are untouched");
    delete[] ones;
    delete[] fives;
    delete[] zeros;
    delete[] handles;
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
