#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

SRWLOCK user_lock = SRWLOCK_INIT;
HANDLE lock_taken = nullptr;
std::atomic<bool> stop_requested{false};

DWORD WINAPI churn_under_lock(void*) {
    AcquireSRWLockExclusive(&user_lock);
    SetEvent(lock_taken);
    while (!stop_requested) {
        void* volatile block = std::malloc(16);
        std::free(block);
    }
    ReleaseSRWLockExclusive(&user_lock);
    return 0;
}

// Built before the mlt lifetime object, so destroyed after the exit gate closed.
// It needs a lock owned by a thread the gate holds, which must not hang the exit.
struct LateLockUser {
    ~LateLockUser() {
        stop_requested = true;
        AcquireSRWLockExclusive(&user_lock);
        ReleaseSRWLockExclusive(&user_lock);
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateLockUser late_lock_user;

}  // namespace

int main() {
    plugin_leak_block();
    mlt::test::keep(std::malloc(24));
    lock_taken = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &churn_under_lock, nullptr, 0, nullptr);
    WaitForSingleObject(lock_taken, INFINITE);
    return mlt::test::finish();
}
