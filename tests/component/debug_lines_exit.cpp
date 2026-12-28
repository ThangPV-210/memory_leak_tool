#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

constexpr DWORD longest_hold_ms = 2000;
HANDLE mutex_taken = nullptr;

DWORD WINAPI hold_mutex(void*) {
    OutputDebugStringA("");
    const HANDLE mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"DBWinMutex");
    WaitForSingleObject(mutex, longest_hold_ms);
    SetEvent(mutex_taken);
    Sleep(longest_hold_ms);
    ReleaseMutex(mutex);
    return 0;
}

}  // namespace

// Usage: [own_thread] <ready event> <go event>. Exits once debug_output_peer has set the second
// one.
int main(int argument_count, char** arguments) {
    mlt::test::keep(std::malloc(24));
    if (argument_count < 3) {
        return 1;
    }
    if (argument_count > 3 && std::strcmp(arguments[1], "own_thread") == 0) {
        mutex_taken = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        CreateThread(nullptr, 0, &hold_mutex, nullptr, 0, nullptr);
        WaitForSingleObject(mutex_taken, INFINITE);
    }
    SetEvent(OpenEventA(EVENT_MODIFY_STATE, FALSE, arguments[argument_count - 2]));
    WaitForSingleObject(OpenEventA(SYNCHRONIZE, FALSE, arguments[argument_count - 1]), INFINITE);
    return mlt::test::finish();
}
