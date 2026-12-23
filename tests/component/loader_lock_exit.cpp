#include <windows.h>

#include <process.h>

#include <cstdlib>
#include <cstring>
#include <iterator>

#include "dll_main_plugin.h"
#include "scenario.h"

namespace {

constexpr DWORD longest_unload_ms = 5000;
constexpr ULONGLONG longest_report_ms = 2500;

HANDLE unload_started = nullptr;
HANDLE report_done = nullptr;
ULONGLONG report_start = 0;
bool exits_twice = false;

void hold_loader_lock() {
    SetEvent(unload_started);
    WaitForSingleObject(report_done, longest_unload_ms);
}

// Runs before the exit report, while the CRT holds its exit lock.
void start_unload() {
    mlt::test::start_thread(&mlt::test::unload_plugin_and_stay);
    WaitForSingleObject(unload_started, INFINITE);
    report_start = GetTickCount64();
}

// Not inlined, so its frame has a source line in Release too.
__declspec(noinline) void leak_block() { mlt::test::keep(std::malloc(40)); }

// The exe's own call to exit has a hook, but the CRT holds its exit lock by then.
void exit_again() {
    exits_twice = true;
    std::exit(0);
}

// Both the thread and qsort put CRT frames on the stack, but no exit has started.
int __cdecl exit_from_compare(const void*, const void*) { std::exit(0); }

unsigned __stdcall sort_and_exit(void*) {
    int values[] = {2, 1};
    std::qsort(values, std::size(values), sizeof(values[0]), &exit_from_compare);
    return 0;
}

struct GlobalLeak {
    ~GlobalLeak() { leak_block(); }
};
GlobalLeak global_leak;

// Built before the mlt lifetime object, so destroyed after the exit report.
struct ReportTimer {
    ~ReportTimer() {
        mlt::test::check(GetTickCount64() - report_start < longest_report_ms,
                         "the exit report waited for the loader lock");
        SetEvent(report_done);
        mlt::test::finish();
        // From here the CRT itself waits forever, with or without mlt.
        if (exits_twice) {
            TerminateProcess(GetCurrentProcess(), 0);
        }
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
ReportTimer report_timer;

}  // namespace

int main(int argc, char** argv) {
    mlt_version();
    mlt::test::load_dll_main_plugin();
    unload_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    report_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::on_plugin_unload(&hold_loader_lock);
    const char* const mode = argc > 1 ? argv[1] : "";
    if (std::strcmp(mode, "nested") == 0) {
        std::atexit(&exit_again);
    }
    std::atexit(&start_unload);
    if (std::strcmp(mode, "crt_callbacks") == 0) {
        _beginthreadex(nullptr, 0, &sort_and_exit, nullptr, 0, nullptr);
        Sleep(INFINITE);
    }
    if (*mode != '\0') {
        // The plugin loaded after mlt.dll, so its call to exit has no hook.
        mlt::test::plugin_export<void (*)()>("plugin_exit")();
    }
    return 0;
}
