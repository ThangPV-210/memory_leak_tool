#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>

namespace mlt::runtime {

// For a lock whose holder may be suspended while the process exits.
constexpr ULONGLONG longest_lock_wait_ms = 1000;
// For a lock that the exiting thread never gets while other threads keep working.
constexpr ULONGLONG longest_busy_lock_wait_ms = 10000;

// Call only once every other thread is gone; false when a killed thread holds the lock.
inline bool reclaim_lock(SRWLOCK& lock) {
    if (!TryAcquireSRWLockExclusive(&lock)) {
        return false;
    }
    // Killed waiters may still be queued and would block the next acquire forever.
    InitializeSRWLock(&lock);
    return true;
}

// A busy lock is free for moments only, so one try in each pause would almost never find it free.
inline bool try_lock_briefly(SRWLOCK& lock) {
    constexpr int try_count = 200;
    for (int count = 0; count < try_count; ++count) {
        if (TryAcquireSRWLockExclusive(&lock)) {
            return true;
        }
        YieldProcessor();
    }
    return false;
}

// Sleeping can take 16 ms, so it is only for a lock that stays taken.
inline void pause_for_lock(ULONGLONG waited_ms) {
    constexpr ULONGLONG switching_ms = 50;
    if (waited_ms < switching_ms) {
        SwitchToThread();
    } else {
        Sleep(1);
    }
}

// For a lock that a suspended thread may hold forever; false when it is still held at the deadline.
inline bool try_lock_until(SRWLOCK& lock, ULONGLONG deadline) {
    const ULONGLONG start = GetTickCount64();
    while (!try_lock_briefly(lock)) {
        const ULONGLONG now = GetTickCount64();
        if (now >= deadline) {
            return false;
        }
        pause_for_lock(now - start);
    }
    return true;
}

enum class LockWait { taken, moving, stuck };

struct LockLimits {
    // Without any progress or activity for this long, the lock counts as stuck.
    ULONGLONG stuck_ms;
    // The wait ends after this long, whatever happens.
    ULONGLONG total_ms;
    // Ends the wait at the first progress, for a caller that does not need the lock now.
    bool progress_is_enough = false;
};

// Tells a lock that busy threads pass on from one whose holder is stopped. read_progress returns a
// number that changes while threads take turns with the lock. read_activity returns one that
// changes while threads work elsewhere: they can keep the holder off the CPU for seconds.
template <class ReadProgress, class ReadActivity>
LockWait wait_for_lock(SRWLOCK& lock, ReadProgress read_progress, ReadActivity read_activity,
                       LockLimits limits) {
    if (TryAcquireSRWLockExclusive(&lock)) {
        return LockWait::taken;
    }
    const ULONGLONG start = GetTickCount64();
    ULONGLONG last_change = start;
    std::uint64_t progress = read_progress();
    bool has_moved = false;
    // Read rarely, since it can be slow.
    std::uint64_t activity = 0;
    bool has_activity = false;
    while (!try_lock_briefly(lock)) {
        const ULONGLONG now = GetTickCount64();
        const std::uint64_t new_progress = read_progress();
        if (new_progress != progress) {
            if (limits.progress_is_enough) {
                return LockWait::moving;
            }
            progress = new_progress;
            last_change = now;
            has_moved = true;
        }
        if (now - start >= limits.total_ms) {
            return has_moved ? LockWait::moving : LockWait::stuck;
        }
        if (!has_activity && now - start >= limits.stuck_ms / 2) {
            activity = read_activity();
            has_activity = true;
        }
        if (now - last_change >= limits.stuck_ms) {
            const std::uint64_t new_activity = read_activity();
            if (new_activity == activity) {
                return LockWait::stuck;
            }
            activity = new_activity;
            last_change = now;
        }
        pause_for_lock(now - start);
    }
    return LockWait::taken;
}

// Does not keep the lock. False when it was neither released nor passed on in time.
template <class ReadProgress, class ReadActivity>
bool is_lock_alive(SRWLOCK& lock, ReadProgress read_progress, ReadActivity read_activity,
                   ULONGLONG stuck_ms = longest_lock_wait_ms) {
    const LockLimits limits{stuck_ms, longest_busy_lock_wait_ms, true};
    const LockWait result = wait_for_lock(lock, read_progress, read_activity, limits);
    if (result == LockWait::taken) {
        ReleaseSRWLockExclusive(&lock);
    }
    return result != LockWait::stuck;
}

// Like try_lock_until in shared mode; also gives up once stop_requested is set.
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
