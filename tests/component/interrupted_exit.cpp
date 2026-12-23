#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

CRITICAL_SECTION lock;
HANDLE report_started = nullptr;

DWORD WINAPI end_during_report(void*) {
    WaitForSingleObject(report_started, INFINITE);
    ExitProcess(0);
}

// mlt sends every line to the debugger too, which raises this exception.
LONG CALLBACK stop_in_report(EXCEPTION_POINTERS* info) {
    constexpr DWORD debug_print = 0x40010006;
    const EXCEPTION_RECORD& record = *info->ExceptionRecord;
    if (record.ExceptionCode == debug_print &&
        std::strstr(reinterpret_cast<const char*>(record.ExceptionInformation[1]), "====") !=
            nullptr) {
        SetEvent(report_started);
        Sleep(INFINITE);
    }
    return EXCEPTION_CONTINUE_SEARCH;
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
    AddVectoredExceptionHandler(1, &stop_in_report);
    CreateThread(nullptr, 0, &end_during_report, nullptr, 0, nullptr);
    return mlt::test::finish();
}
