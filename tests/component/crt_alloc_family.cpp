#include <crtdbg.h>
#include <malloc.h>
#include <mbstring.h>

#include <cstdlib>
#include <cstring>
#include <cwchar>

#include "scenario.h"

#ifdef _DEBUG
// Exported by the debug CRT, but in no header.
extern "C" __declspec(dllimport) unsigned char* __cdecl _mbsdup_dbg(const unsigned char*, int,
                                                                    const char*, int);
#endif

namespace {

using mlt::test::keep;

constexpr int normal = _NORMAL_BLOCK;
constexpr const char* file = __FILE__;
const auto* const mbs_text = reinterpret_cast<const unsigned char*>("mbsdup");

struct Case {
    const char* name;
    void (*allocate)();
    bool is_aligned;
};

void keep_dupenv() {
    char* value = nullptr;
    mlt::test::check(_dupenv_s(&value, nullptr, "MLT_FAMILY") == 0, "_dupenv_s");
    keep(value);
}

void keep_wdupenv() {
    wchar_t* value = nullptr;
    std::size_t count = 0;
    mlt::test::check(_wdupenv_s(&value, &count, L"MLT_FAMILY") == 0 && count == 13, "_wdupenv_s");
    keep(value);
}

void keep_dupenv_dbg() {
    char* value = nullptr;
    mlt::test::check(_dupenv_s_dbg(&value, nullptr, "MLT_FAMILY", normal, file, 1) == 0, "_dbg");
    keep(value);
}

void keep_wdupenv_dbg() {
    wchar_t* value = nullptr;
    mlt::test::check(_wdupenv_s_dbg(&value, nullptr, L"MLT_FAMILY", normal, file, 1) == 0, "_dbg");
    keep(value);
}

// Each function runs on its own line, and each leak has its own size.
const Case cases[] = {
    {"recalloc", [] { keep(_recalloc(std::malloc(10), 3, 41)); }, false},
    {"expand", [] { keep(_expand(std::malloc(200), 101)); }, false},
    {"aligned_realloc", [] { keep(_aligned_realloc(_aligned_malloc(10, 64), 102, 64)); }, true},
    {"aligned_recalloc", [] { keep(_aligned_recalloc(_aligned_malloc(10, 64), 3, 35, 64)); }, true},
    {"aligned_offset_malloc", [] { keep(_aligned_offset_malloc(106, 64, 5)); }, true},
    {"aligned_offset_realloc",
     [] { keep(_aligned_offset_realloc(_aligned_offset_malloc(10, 64, 5), 107, 64, 5)); }, true},
    {"aligned_offset_recalloc",
     [] { keep(_aligned_offset_recalloc(_aligned_offset_malloc(10, 64, 5), 2, 54, 64, 5)); }, true},
    {"strdup", [] { keep(_strdup("strdup text")); }, false},
    {"wcsdup", [] { keep(_wcsdup(L"wcsdup text")); }, false},
    {"mbsdup", [] { keep(_mbsdup(mbs_text)); }, false},
    {"dupenv_s", &keep_dupenv, false},
    {"wdupenv_s", &keep_wdupenv, false},
#ifdef _DEBUG
    {"malloc_dbg", [] { keep(_malloc_dbg(201, normal, file, 1)); }, false},
    {"calloc_dbg", [] { keep(_calloc_dbg(2, 101, normal, file, 1)); }, false},
    {"realloc_dbg", [] { keep(_realloc_dbg(std::malloc(10), 203, normal, file, 1)); }, false},
    {"recalloc_dbg", [] { keep(_recalloc_dbg(std::malloc(10), 2, 102, normal, file, 1)); }, false},
    {"expand_dbg", [] { keep(_expand_dbg(std::malloc(300), 205, normal, file, 1)); }, false},
    {"aligned_malloc_dbg", [] { keep(_aligned_malloc_dbg(206, 64, file, 1)); }, true},
    {"aligned_free_dbg",
     [] {
         _aligned_free_dbg(_aligned_malloc(10, 64));
         keep(_aligned_malloc(207, 64));
     },
     true},
    {"aligned_realloc_dbg",
     [] { keep(_aligned_realloc_dbg(_aligned_malloc(10, 64), 208, 64, file, 1)); }, true},
    {"aligned_recalloc_dbg",
     [] { keep(_aligned_recalloc_dbg(_aligned_malloc(10, 64), 11, 19, 64, file, 1)); }, true},
    {"aligned_offset_malloc_dbg", [] { keep(_aligned_offset_malloc_dbg(210, 64, 5, file, 1)); },
     true},
    {"aligned_offset_realloc_dbg",
     [] {
         void* const block = _aligned_offset_malloc(10, 64, 5);
         keep(_aligned_offset_realloc_dbg(block, 211, 64, 5, file, 1));
     },
     true},
    {"aligned_offset_recalloc_dbg",
     [] {
         void* const block = _aligned_offset_malloc(10, 64, 5);
         keep(_aligned_offset_recalloc_dbg(block, 2, 106, 64, 5, file, 1));
     },
     true},
    {"strdup_dbg", [] { keep(_strdup_dbg("strdup dbg text", normal, file, 1)); }, false},
    {"wcsdup_dbg", [] { keep(_wcsdup_dbg(L"wcsdup dbg text", normal, file, 1)); }, false},
    {"mbsdup_dbg", [] { keep(_mbsdup_dbg(mbs_text, normal, file, 1)); }, false},
    {"dupenv_s_dbg", &keep_dupenv_dbg, false},
    {"wdupenv_s_dbg", &keep_wdupenv_dbg, false},
#endif
};

}  // namespace

// Usage: <case> [free]. Leaks one block, or frees it too.
int main(int argc, char** argv) {
    _putenv_s("MLT_FAMILY", "dupenv value");
    bool found = false;
    for (const Case& current : cases) {
        if (argc < 2 || std::strcmp(argv[1], current.name) != 0) {
            continue;
        }
        found = true;
        current.allocate();
        mlt::test::check(mlt::test::kept_block != nullptr, "the call returns a block");
        if (argc > 2) {
            current.is_aligned ? _aligned_free(mlt::test::kept_block)
                               : std::free(mlt::test::kept_block);
        }
    }
    mlt::test::check(found, "the case exists");
    return mlt::test::finish();
}
