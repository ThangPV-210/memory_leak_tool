#include <crtdbg.h>
#include <malloc.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

// Keeps the compiler from seeing which call the block came from.
void* hidden(void* block) {
    mlt::test::keep(block);
    return mlt::test::kept_block;
}

}  // namespace

int main() {
    // A call that reached the debug CRT would open a dialog box and wait.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    // A refused block stays alive, so the right call can still free it.
    void* const aligned = _aligned_malloc(101, 64);
    mlt::test::check(_recalloc(hidden(aligned), 1, 500) == nullptr, "_recalloc refuses");
    _aligned_free(aligned);
    void* const plain = std::malloc(102);
    mlt::test::check(_aligned_realloc(hidden(plain), 500, 64) == nullptr, "aligned refuses");
    std::free(plain);

    void* const freed = std::malloc(103);
    std::free(hidden(freed));
    mlt::test::check(_recalloc(mlt::test::kept_block, 1, 500) == nullptr, "a freed block");
    void* const freed_aligned = _aligned_malloc(104, 64);
    _aligned_free(hidden(freed_aligned));
    mlt::test::check(_aligned_recalloc(mlt::test::kept_block, 1, 500, 64) == nullptr,
                     "a freed aligned block");

    char* const block = static_cast<char*>(std::malloc(105));
    // An old aligned header left in the block would make the address look valid.
    std::memset(block, 0, 105);
    // No block starts at 8 past a multiple of 16, so this is never the freed block above.
    mlt::test::check(_aligned_offset_realloc(hidden(block + 40), 500, 64, 8) == nullptr,
                     "an address inside a block");
    std::free(block);

    // The new record knows how to free the block.
    std::free(hidden(_aligned_realloc(nullptr, 106, 64)));
    _aligned_free(hidden(_recalloc(std::malloc(10), 1, 107)));
    std::free(hidden(_aligned_offset_malloc(108, 64, 8)));

    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
