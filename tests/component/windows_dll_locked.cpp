#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "scenario.h"
#include "unhooked_crt.h"
#include "windows_plugin.h"

namespace {

constexpr std::size_t array_size = 200'000;
constexpr int max_copy_count = 100;

char* arrays[16] = {};
char text[array_size] = {};

}  // namespace

// mlt misses the frees of the DLL, so the free of a copy at an old address must not be judged.
int main() {
    for (char*& array : arrays) {
        array = new char[array_size];
    }
    for (char* const array : arrays) {
        windows_free(array);
    }
    std::memset(text, 'a', array_size - 1);
    char* copy = nullptr;
    bool found = false;
    for (int count = 0; count < max_copy_count && !found; ++count) {
        copy = mlt::test::unseen_strdup(text);
        found = std::find(std::begin(arrays), std::end(arrays), copy) != std::end(arrays);
    }
    std::free(copy);
    mlt::test::check(found, "_strdup reuses the address of an array");
    return mlt::test::finish();
}
