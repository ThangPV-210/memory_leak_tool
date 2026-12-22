#include <cstdint>
#include <cstdlib>

#include "scenario.h"

namespace {

int global_numbers[16];
// Looks like the header of an aligned block that starts at a foreign live block.
alignas(16) void* forged_header[4];

void* hidden(void* address) {
    mlt::test::keep(address);
    return mlt::test::kept_block;
}

}  // namespace

int main() {
    int local_numbers[16] = {};
    char* const block = static_cast<char*>(std::malloc(64));
    std::free(hidden(local_numbers));
    delete static_cast<int*>(hidden(global_numbers + 4));
    std::free(hidden(block + 16));
    delete[] static_cast<char*>(hidden(block + 5));
    _aligned_free(hidden(global_numbers + 8));
    std::free(hidden(reinterpret_cast<void*>(std::uintptr_t{0xdeadbeefdeadbee0})));
    _aligned_free(hidden(reinterpret_cast<void*>(std::uintptr_t{0x10})));
    forged_header[0] = block;
    forged_header[1] = block;
    _aligned_free(hidden(&forged_header[2]));
    mlt::test::check(_msize(block) == 64, "the foreign block is still alive");
    std::free(block);
    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
