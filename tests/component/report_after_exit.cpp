#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

HANDLE exit_report_printed = nullptr;
HANDLE leaked = nullptr;

DWORD WINAPI leak_when_told(void*) {
    WaitForSingleObject(exit_report_printed, INFINITE);
    mlt::test::keep(std::malloc(77));
    SetEvent(leaked);
    return 0;
}

// Built before the mlt lifetime object, so destroyed after the exit report.
struct LateReporter {
    ~LateReporter() {
        if (leaked != nullptr) {
            SetEvent(exit_report_printed);
            WaitForSingleObject(leaked, INFINITE);
        }
        mlt_report();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateReporter late_reporter;

}  // namespace

// With "leak" a thread leaks a block between the exit report and the last one.
int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "leak") == 0) {
        exit_report_printed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        leaked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CreateThread(nullptr, 0, &leak_when_told, nullptr, 0, nullptr);
    }
    return mlt::test::finish();
}
