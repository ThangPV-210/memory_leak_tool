#include <windows.h>

#include <cstdlib>
#include <string_view>

#include "replace_import.h"
#include "scenario.h"

namespace {

CRITICAL_SECTION lock;
HANDLE report_started = nullptr;

DWORD WINAPI end_during_report(void*) {
    WaitForSingleObject(report_started, INFINITE);
    ExitProcess(0);
}

// Takes the place of WriteFile in mlt.dll and stops after the header of the report.
BOOL WINAPI stop_in_report(HANDLE file, const void* data, DWORD size, DWORD* written,
                           OVERLAPPED* overlapped) {
    const BOOL is_written = WriteFile(file, data, size, written, overlapped);
    const std::string_view text(static_cast<const char*>(data), size);
    if (text.find("====") != std::string_view::npos) {
        SetEvent(report_started);
        Sleep(INFINITE);
    }
    return is_written;
}

}  // namespace

// Another thread ends the process while this one prints the exit report and owns the lock.
int main() {
    mlt_version();
    InitializeCriticalSection(&lock);
    EnterCriticalSection(&lock);
    // Loaded after mlt.dll, so it detaches first and meets the orphaned lock.
    const FARPROC wait_for =
        GetProcAddress(LoadLibraryW(L"late_detach_plugin.dll"), "late_plugin_wait_for");
    reinterpret_cast<void (*)(CRITICAL_SECTION*)>(wait_for)(&lock);
    mlt::test::keep(std::malloc(24));
    report_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::check(mlt::test::replace_mlt_import("WriteFile", &stop_in_report),
                     "mlt.dll writes through the test");
    CreateThread(nullptr, 0, &end_during_report, nullptr, 0, nullptr);
    return mlt::test::finish();
}
