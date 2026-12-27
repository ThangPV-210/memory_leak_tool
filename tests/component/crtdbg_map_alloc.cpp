#define _CRTDBG_MAP_ALLOC
#include <crtdbg.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include "scenario.h"

// In Debug, every call below is a macro for the _dbg function of the CRT.
int main() {
    mlt::test::keep(malloc(123));

    free(_recalloc(realloc(calloc(2, 10), 30), 5, 10));
    free(_expand(malloc(100), 90));
    _aligned_free(_aligned_recalloc(_aligned_realloc(_aligned_malloc(10, 32), 20, 32), 3, 10, 32));
    void* const offset_block =
        _aligned_offset_realloc(_aligned_offset_malloc(20, 32, 4), 30, 32, 4);
    _aligned_free(_aligned_offset_recalloc(offset_block, 4, 10, 32, 4));
    free(_strdup("text"));
    free(_wcsdup(L"text"));
    char* path = nullptr;
    mlt::test::check(_dupenv_s(&path, nullptr, "PATH") == 0 && path != nullptr, "_dupenv_s");
    free(path);
    wchar_t* wide_path = nullptr;
    mlt::test::check(_wdupenv_s(&wide_path, nullptr, L"PATH") == 0 && wide_path != nullptr,
                     "_wdupenv_s");
    free(wide_path);
#ifdef _DEBUG
    // The debug operator new calls _malloc_dbg too, so this must not be a mismatch.
    ::operator delete(malloc(20));
    ::operator delete[](malloc(30));
#endif
    return mlt::test::finish();
}
