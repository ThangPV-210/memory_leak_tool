#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

extern "C" __declspec(dllimport) void late_plugin_wait_for(CRITICAL_SECTION* lock);
extern "C" __declspec(dllimport) void plugin_keep_block();

namespace {

CRITICAL_SECTION lock;
HANDLE lock_held = nullptr;

// ExitProcess kills this thread, so nobody releases the lock.
DWORD WINAPI hold_lock(void*) {
    EnterCriticalSection(&lock);
    SetEvent(lock_held);
    Sleep(INFINITE);
    return 0;
}

}  // namespace

// The orphaned lock stops the process only after mlt has printed its exit report.
int main(int argc, char** argv) {
    InitializeCriticalSection(&lock);
    lock_held = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, &hold_lock, nullptr, 0, nullptr));
    WaitForSingleObject(lock_held, INFINITE);
    late_plugin_wait_for(&lock);
    plugin_keep_block();
    mlt::test::keep(std::malloc(24));
    const int exit_code = mlt::test::finish();
    if (argc > 1 && std::strcmp(argv[1], "ExitProcess") == 0) {
        ExitProcess(exit_code);
    }
    return exit_code;
}
