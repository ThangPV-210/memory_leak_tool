#pragma once

#include <windows.h>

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

}  // namespace mlt::runtime
