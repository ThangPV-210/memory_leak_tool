#pragma once

#include <windows.h>

namespace mlt::runtime {

// Only valid once every other thread is gone; false when a killed thread holds the lock.
// A free lock may still queue killed waiters, which would block the next acquire forever.
inline bool reclaim_lock(SRWLOCK& lock) {
    if (!TryAcquireSRWLockExclusive(&lock)) {
        return false;
    }
    InitializeSRWLock(&lock);
    return true;
}

}  // namespace mlt::runtime
