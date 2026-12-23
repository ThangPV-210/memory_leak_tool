#include <windows.h>

#include <process.h>

#include <cstdlib>
#include <cstring>
#include <iterator>

#include "dll_main_plugin.h"
#include "raw_export.h"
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

// Modes: nested, crt_callbacks, unhooked, and unawaited for a plugin without global destructors,
// for which the exit report does not wait.
int main(int argc, char** argv) {
    mlt_version();
    const auto has_mode = [argc, argv](const char* mode) {
        for (int index = 1; index < argc; ++index) {
            if (std::strcmp(argv[index], mode) == 0) {
                return true;
            }
        }
        return false;
    };
    mlt::test::load_dll_main_plugin(has_mode("unawaited") ? L"no_crt_main_plugin.dll"
                                                          : L"dll_main_plugin.dll");
    unload_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    report_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::on_plugin_unload(&hold_loader_lock);
    if (has_mode("nested")) {
        std::atexit(&exit_again);
    }
    std::atexit(&start_unload);
    if (has_mode("crt_callbacks")) {
        _beginthreadex(nullptr, 0, &sort_and_exit, nullptr, 0, nullptr);
        Sleep(INFINITE);
    }
    if (has_mode("unhooked")) {
        const wchar_t* const crt =
            GetModuleHandleW(L"ucrtbased.dll") != nullptr ? L"ucrtbased.dll" : L"ucrtbase.dll";
        mlt::test::raw_export<void (*)(int)>(crt, "exit")(0);
    }
    if (has_mode("nested")) {
        mlt::test::plugin_export<void (*)()>("plugin_exit")();
    }
    return 0;
}
