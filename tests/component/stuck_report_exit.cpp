#include <windows.h>

#include <cstdlib>

#include "leak_paths.h"
#include "replace_import.h"
#include "scenario.h"

#ifdef USER_DLL
extern "C" __declspec(dllimport) void plugin_leak_block();
#endif

namespace {

DWORD WINAPI report(void*) {
    mlt_report();
    return 0;
}

// Takes the place of OutputDebugString, whose lock a thread stopped inside it keeps for good.
void WINAPI wait_for_stopped_thread(const char*) {
    mlt::test::check(false, "nothing goes to the debugger");
    Sleep(INFINITE);
}

// Leaves a thread inside mlt_report for good: nobody reads the pipe that it prints to, and the
// report is longer than the pipe. The thread holds the lock of the symbols, but none of Windows.
void leave_thread_in_report() {
    const HANDLE real_stderr = GetStdHandle(STD_ERROR_HANDLE);
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    CreatePipe(&read_end, &write_end, nullptr, 1);
    SetStdHandle(STD_ERROR_HANDLE, write_end);
    const HANDLE thread = CreateThread(nullptr, 0, &report, nullptr, 0, nullptr);
    DWORD printed_bytes = 0;
    while (printed_bytes == 0 && WaitForSingleObject(thread, 1) == WAIT_TIMEOUT) {
        PeekNamedPipe(read_end, nullptr, 0, nullptr, &printed_bytes, nullptr);
    }
    constexpr DWORD settle_ms = 500;
    mlt::test::check(WaitForSingleObject(thread, settle_ms) == WAIT_TIMEOUT,
                     "the thread stays inside mlt_report");
    SetStdHandle(STD_ERROR_HANDLE, real_stderr);
    mlt::test::check(mlt::test::replace_mlt_import("OutputDebugStringA", &wait_for_stopped_thread),
                     "mlt.dll writes to the debugger through the test");
}

void leave_thread_late() {
    leave_thread_in_report();
    mlt::test::finish();
}

}  // namespace

// With an argument the thread gets stuck once the symbols for the exit are loaded.
int main(int argument_count, char**) {
#ifdef USER_DLL
    plugin_leak_block();
#endif
    mlt::test::leak_at_every_path();
    mlt::test::keep(std::malloc(24000));
    if (argument_count > 1) {
        std::atexit(&leave_thread_late);
        return 0;
    }
    leave_thread_late();
    return 0;
}
