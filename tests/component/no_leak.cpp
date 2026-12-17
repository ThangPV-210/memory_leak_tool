#include <malloc.h>

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>
#include "scenario.h"

int main() {
    std::free(std::malloc(40));
    std::free(std::calloc(4, 10));
    std::free(std::realloc(std::malloc(8), 4096));
    delete new int(7);
    delete[] new char[100];

    void* aligned = _aligned_malloc(256, 64);
    mlt::test::check(reinterpret_cast<std::uintptr_t>(aligned) % 64 == 0, "aligned block");
    _aligned_free(aligned);

    void* sized = std::malloc(24);
    mlt::test::check(_msize(sized) == 24, "_msize passes through");
    std::free(sized);

    {
        std::vector<std::string> words(16, std::string(64, 'x'));
        auto shared = std::make_shared<std::vector<int>>(1000, 1);
        mlt::test::check(words.size() == 16 && shared->size() == 1000, "containers");
    }

    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
