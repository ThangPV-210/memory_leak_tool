#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <string>

#include "exit_timer.h"
#include "lock_holder.h"
#include "program_threads.h"
#include "scenario.h"

extern "C" __declspec(dllimport) void mlt_report_at_exit(void);

// Usage: MODE [MILLISECONDS]. A program for watch_host.
namespace {

constexpr DWORD growth_pause_ms = 10;
// Of 200 ms in all.
constexpr ULONGLONG shortest_full_stop_ms = 150;
constexpr ULONGLONG longest_later_stop_ms = 100;

__declspec(noinline) void leak_block() { mlt::test::keep(std::malloc(32)); }

void grow_for(ULONGLONG duration_ms) {
    const ULONGLONG end = GetTickCount64() + duration_ms;
    while (GetTickCount64() < end) {
        leak_block();
        Sleep(growth_pause_ms);
    }
}

int mlt_thread_count() {
    int count = 0;
    mlt::test::visit_threads_of(L"mlt.dll", [&count](HANDLE) { ++count; });
    return count;
}

// Allocates nothing meanwhile, since a malloc could wait for the same lock.
void hold_a_shard_lock(ULONGLONG duration_ms) {
    mlt::test::want_shard_lock = true;
    mlt::test::start_lock_workers();
    mlt::test::check(mlt::test::suspend_lock_holder(), "worker caught holding the mlt lock");
    Sleep(static_cast<DWORD>(duration_ms));
    ResumeThread(mlt::test::worker);
}

ULONGLONG timed_stop() {
    const ULONGLONG start = GetTickCount64();
    // Stops the thread for mlt_watch first, and the second call does nothing else.
    mlt_report_at_exit();
    return GetTickCount64() - start;
}

void stop_a_suspended_thread() {
    mlt::test::check(mlt_thread_count() == 1, "one mlt thread to suspend");
    mlt::test::visit_threads_of(L"mlt.dll", [](HANDLE thread) {
        SuspendThread(thread);
        mlt::test::check(timed_stop() >= shortest_full_stop_ms, "the exit waits for the thread");
        mlt::test::check(timed_stop() < longest_later_stop_ms, "it waits only once");
        ResumeThread(thread);
    });
}

void stop_a_writing_thread() {
    mlt_report_at_exit();
    const ULONGLONG deadline = GetTickCount64() + 5000;
    while (mlt_thread_count() != 0 && GetTickCount64() < deadline) {
        Sleep(growth_pause_ms);
    }
    mlt::test::check(mlt_thread_count() == 0, "the thread gives up its write");
}

// The child inherits MLT_WATCH_PIPE and finds the pipe taken.
void run_child(const char* program) {
    std::string command_line = '"' + std::string(program) + "\" unwatched";
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    mlt::test::check(CreateProcessA(nullptr, command_line.data(), nullptr, nullptr, TRUE, 0,
                                    nullptr, nullptr, &startup, &child) != 0,
                     "the child starts");
    WaitForSingleObject(child.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(child.hProcess, &exit_code);
    mlt::test::check(exit_code == 0, "the child exits with 0");
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
}

DWORD WINAPI grow_as_last_thread(void* duration_ms) {
    grow_for(reinterpret_cast<ULONGLONG>(duration_ms));
    mlt::test::give_up_with_windows_threads();
    return static_cast<DWORD>(mlt::test::finish()) + 7;
}

}  // namespace

int main(int argc, char** argv) {
    const char* const mode = argc > 1 ? argv[1] : "";
    const ULONGLONG duration_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 0;
    if (std::strcmp(mode, "grow") == 0) {
        mlt::test::check(mlt_thread_count() == 1, "one mlt thread");
        grow_for(duration_ms);
    } else if (std::strcmp(mode, "timed_exit") == 0) {
        grow_for(duration_ms);
        mlt::test::main_end_ms = GetTickCount64();
    } else if (std::strcmp(mode, "unwatched") == 0) {
        mlt::test::check(mlt_thread_count() == 0, "no mlt thread");
        leak_block();
    } else if (std::strcmp(mode, "stop_suspended") == 0) {
        grow_for(duration_ms);
        stop_a_suspended_thread();
    } else if (std::strcmp(mode, "stop_writing") == 0) {
        grow_for(duration_ms);
        stop_a_writing_thread();
    } else if (std::strcmp(mode, "child") == 0) {
        grow_for(duration_ms);
        run_child(argv[0]);
    } else if (std::strcmp(mode, "last_thread") == 0) {
        CloseHandle(CreateThread(nullptr, 0, &grow_as_last_thread,
                                 reinterpret_cast<void*>(duration_ms), 0, nullptr));
        ExitThread(3);
    } else if (std::strcmp(mode, "locked_shard") == 0) {
        hold_a_shard_lock(duration_ms);
        // The exit with running workers is not the subject here.
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(mlt::test::finish()));
    }
    return mlt::test::finish();
}
