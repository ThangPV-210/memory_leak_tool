#pragma once

#include <windows.h>

#include <atomic>

namespace mlt::runtime {

// Call only once every other thread is gone; false when a killed thread holds the lock.
inline bool reclaim_lock(SRWLOCK& lock) {
    if (!TryAcquireSRWLockExclusive(&lock)) {
        return false;
    }
    // Killed waiters may still be queued and would block the next acquire forever.
    InitializeSRWLock(&lock);
    return true;
}

// For a lock that a suspended thread may hold forever; false when it is still held at the deadline.
inline bool try_lock_until(SRWLOCK& lock, ULONGLONG deadline) {
    while (!TryAcquireSRWLockExclusive(&lock)) {
        if (GetTickCount64() >= deadline) {
            return false;
        }
        Sleep(1);
    }
    return true;
}

// The same in shared mode; also gives up once stop_requested is set.
inline bool try_lock_shared_until(SRWLOCK& lock, ULONGLONG deadline,
                                  const std::atomic<bool>& stop_requested) {
    while (!TryAcquireSRWLockShared(&lock)) {
        if (stop_requested || GetTickCount64() >= deadline) {
            return false;
        }
        Sleep(1);
    }
    return true;
}

// False when the lock never got free before the deadline.
inline bool wait_until_free(SRWLOCK& lock, ULONGLONG deadline) {
    if (!try_lock_until(lock, deadline)) {
        return false;
    }
    ReleaseSRWLockExclusive(&lock);
    return true;
}

}  // namespace mlt::runtime
