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
    // Loaded after mlt.dll, so the exit report does not wait for its destructors.
    const FARPROC prepare =
        GetProcAddress(LoadLibraryW(L"lock_waiting_plugin.dll"), "plugin_prepare");
    reinterpret_cast<void (*)(CRITICAL_SECTION*, HANDLE)>(prepare)(&lock, nullptr);
    mlt::test::keep(std::malloc(24));
    report_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::check(mlt::test::replace_mlt_import("WriteFile", &stop_in_report),
                     "mlt.dll writes through the test");
    CreateThread(nullptr, 0, &end_during_report, nullptr, 0, nullptr);
    return mlt::test::finish();
}
