#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "first_scan.h"
#include "program_threads.h"
#include "scenario.h"
#include "thread_block.h"

extern "C" __declspec(dllimport) bool plugin_has_block();

// Usage: return|exit|ExitThread. Has no leak, unless blocks of the thread for mlt_watch count.
namespace {

constexpr DWORD longest_scan_wait_ms = 30'000;

#ifndef ONLY_DLL_BLOCK
thread_local mlt::test::ThreadBlock exe_block;
#endif

}  // namespace

int main(int argc, char** argv) {
    const char* const way = argc > 1 ? argv[1] : "";
    // Imported before mlt.dll, so Windows calls it first when a thread starts.
    mlt::test::check(plugin_has_block(), "the DLL has a block of the main thread");
#ifndef ONLY_DLL_BLOCK
    mlt::test::check(exe_block.block != nullptr, "the exe has one too");
#endif
    // On a busy PC the thread of mlt.dll may not run for a while.
    const HANDLE first_scan = mlt::test::open_first_scan_event(GetCurrentProcessId());
    mlt::test::check(WaitForSingleObject(first_scan, longest_scan_wait_ms) == WAIT_OBJECT_0,
                     "the first scan comes");
    if (std::strcmp(way, "exit") == 0) {
        std::exit(mlt::test::finish());
    }
    if (std::strcmp(way, "ExitThread") == 0) {
        mlt::test::wait_for_windows_threads();
        ExitThread(static_cast<DWORD>(mlt::test::finish()));
    }
    return mlt::test::finish();
}
