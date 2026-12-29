#include <windows.h>

#include <cstdlib>

#include "raw_export.h"
#include "scenario.h"
#include "windows_plugin.h"

#ifdef _DEBUG
#define UCRT_NAME L"ucrtbased.dll"
#else
#define UCRT_NAME L"ucrtbase.dll"
#endif

namespace {

using FreeFn = void(__cdecl*)(void*);

constexpr int round_count = 1000;

// Reuses addresses, so a call that mlt misses leaves a stale record for the next one.
void cross_free() {
    for (int round = 0; round < round_count; ++round) {
        windows_free(std::malloc(40));
        std::free(windows_malloc(40));
        std::free(windows_realloc(windows_malloc(40), 41));
        windows_free(std::realloc(windows_malloc(40), 41));
        windows_free_dbg(windows_malloc(40));
    }
}

}  // namespace

// The DLL calls the wrappers and mlt tracks its blocks too. Only one of them leaks.
int main() {
    cross_free();
    const auto free_wrapper =
        reinterpret_cast<FreeFn>(GetProcAddress(GetModuleHandleW(UCRT_NAME), "_o_free"));
    mlt::test::check(free_wrapper != mlt::test::raw_export<FreeFn>(UCRT_NAME, "_o_free"),
                     "GetProcAddress returns the hook");
    free_wrapper(std::malloc(42));
    mlt::test::keep(windows_malloc(47));
    return mlt::test::finish();
}
