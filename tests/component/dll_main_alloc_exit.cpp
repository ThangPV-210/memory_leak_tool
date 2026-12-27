#include <windows.h>

#include <cstdlib>

#include "dll_main_plugin.h"
#include "scenario.h"

namespace {

// Long enough for main to reach the loader lock inside exit.
constexpr DWORD exit_head_start_ms = 300;

HANDLE dll_main_entered = nullptr;
HANDLE report_done = nullptr;
// Live together, so they need every shard lock.
void* blocks[4096];

void allocate_in_dll_main() {
    SetEvent(dll_main_entered);
    Sleep(exit_head_start_ms);
    for (void*& block : blocks) {
        block = std::malloc(16);
    }
    for (void* const block : blocks) {
        std::free(block);
    }
}

DWORD WINAPI stay(void*) {
    Sleep(INFINITE);
    return 0;
}

DWORD WINAPI report_and_stay(void*) {
    WaitForSingleObject(dll_main_entered, INFINITE);
    mlt_report();
    SetEvent(report_done);
    Sleep(INFINITE);
    return 0;
}

// Destroyed after the exit report, or ExitProcess could kill the thread before its report is out.
struct ReportWaiter {
    ~ReportWaiter() { WaitForSingleObject(report_done, INFINITE); }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
ReportWaiter report_waiter;

}  // namespace

int main() {
    mlt::test::keep(std::malloc(24));
    mlt::test::load_dll_main_plugin();
    dll_main_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    report_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::start_thread(&report_and_stay);
    // Its own thread attach must not run the callback.
    Sleep(100);
    mlt::test::on_plugin_thread_attach(&allocate_in_dll_main);
    mlt::test::start_thread(&stay);
    WaitForSingleObject(dll_main_entered, INFINITE);
    return mlt::test::finish();
}
