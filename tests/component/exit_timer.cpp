#include <windows.h>

#include "exit_timer.h"

// Destroyed after the object of mlt that prints the exit report.
#pragma warning(disable : 4074)
#pragma init_seg(compiler)

namespace {

struct ExitTimer {
    ~ExitTimer() {
        if (mlt::test::main_end_ms != 0) {
            const ULONGLONG exit_ms = GetTickCount64() - mlt::test::main_end_ms;
            TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exit_ms));
        }
    }
};

ExitTimer exit_timer;

}  // namespace

unsigned long long mlt::test::main_end_ms = 0;
