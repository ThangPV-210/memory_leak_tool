#include <windows.h>

namespace {

CRITICAL_SECTION* awaited_lock = nullptr;

void write_line(const char* line, DWORD length) {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line, length, &written, nullptr);
}

}  // namespace

extern "C" __declspec(dllexport) void late_plugin_wait_for(CRITICAL_SECTION* lock) {
    awaited_lock = lock;
}

// Without the CRT startup, mlt does not wait for this DLL and prints before it detaches.
extern "C" BOOL WINAPI plugin_entry(HINSTANCE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_DETACH && awaited_lock != nullptr) {
        constexpr char waits[] = "late plugin waits\n";
        write_line(waits, sizeof(waits) - 1);
        EnterCriticalSection(awaited_lock);
        constexpr char detached[] = "SCENARIO FAIL: nobody held the lock\n";
        write_line(detached, sizeof(detached) - 1);
    }
    return TRUE;
}
