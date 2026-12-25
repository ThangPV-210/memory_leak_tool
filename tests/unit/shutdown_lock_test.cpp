#include "runtime/shutdown_lock.h"

#include <gtest/gtest.h>

#include <cstdint>

using mlt::runtime::is_lock_alive;
using mlt::runtime::LockWait;
using mlt::runtime::reclaim_lock;
using mlt::runtime::wait_for_lock;

namespace {

constexpr ULONGLONG stuck_ms = 100;
constexpr ULONGLONG never_ms = 60000;

std::uint64_t stand_still() { return 7; }

}  // namespace

TEST(ShutdownLock, FailsWhileHeld) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    EXPECT_FALSE(reclaim_lock(lock));
    ReleaseSRWLockExclusive(&lock);
    EXPECT_TRUE(reclaim_lock(lock));
}

TEST(ShutdownLock, DropsDeadWaiters) {
    // Free lock word left by killed waiters: queue pointer plus the contended and waking bits.
    constexpr std::uintptr_t contended_and_waking = 6;
    alignas(16) unsigned char dead_waiter[64] = {};
    SRWLOCK lock = SRWLOCK_INIT;
    lock.Ptr = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(dead_waiter) |
                                       contended_and_waking);
    EXPECT_TRUE(reclaim_lock(lock));
    EXPECT_EQ(lock.Ptr, nullptr);
}

// The lock is taken at every try, for longer than stuck_ms, while its owners take turns.
TEST(LockWait, ProgressKeepsABusyLockFromCountingAsStuck) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    const ULONGLONG start = GetTickCount64();
    std::uint64_t turn = 0;
    const auto take_turns = [&] {
        if (GetTickCount64() - start >= 4 * stuck_ms) {
            ReleaseSRWLockExclusive(&lock);
        }
        return ++turn;
    };
    ASSERT_EQ(wait_for_lock(lock, take_turns, &stand_still, {stuck_ms, never_ms}), LockWait::taken);
    ReleaseSRWLockExclusive(&lock);
    EXPECT_GE(GetTickCount64() - start, 4 * stuck_ms);
}

TEST(LockWait, LockWithoutProgressIsStuckOnTime) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    const ULONGLONG start = GetTickCount64();
    EXPECT_EQ(wait_for_lock(lock, &stand_still, &stand_still, {stuck_ms, never_ms}),
              LockWait::stuck);
    EXPECT_FALSE(is_lock_alive(lock, &stand_still, &stand_still, stuck_ms));
    const ULONGLONG waited = GetTickCount64() - start;
    EXPECT_GE(waited, 2 * stuck_ms);
    EXPECT_LT(waited, never_ms);
    ReleaseSRWLockExclusive(&lock);
}

TEST(LockWait, ProgressDoesNotExtendTheWaitForever) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    std::uint64_t turn = 0;
    const auto take_turns = [&turn] { return ++turn; };
    EXPECT_EQ(wait_for_lock(lock, take_turns, &stand_still, {never_ms, stuck_ms}),
              LockWait::moving);
    // One turn proves enough when the caller does not need the lock.
    EXPECT_TRUE(is_lock_alive(lock, take_turns, &stand_still, never_ms));
    ReleaseSRWLockExclusive(&lock);
}

// The threads that work elsewhere can keep the holder off the CPU.
TEST(LockWait, ActivityElsewhereKeepsALockFromCountingAsStuck) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    const ULONGLONG start = GetTickCount64();
    std::uint64_t work = 0;
    const auto run_holder_late = [&] {
        if (GetTickCount64() - start >= 3 * stuck_ms) {
            ReleaseSRWLockExclusive(&lock);
        }
        return ++work;
    };
    ASSERT_EQ(wait_for_lock(lock, &stand_still, run_holder_late, {stuck_ms, never_ms}),
              LockWait::taken);
    ReleaseSRWLockExclusive(&lock);
    EXPECT_GE(GetTickCount64() - start, 3 * stuck_ms);
}

TEST(LockWait, ActivityElsewhereDoesNotExtendTheWaitForever) {
    SRWLOCK lock = SRWLOCK_INIT;
    AcquireSRWLockExclusive(&lock);
    const ULONGLONG start = GetTickCount64();
    std::uint64_t work = 0;
    const auto keep_working = [&work] { return ++work; };
    EXPECT_EQ(wait_for_lock(lock, &stand_still, keep_working, {stuck_ms, 4 * stuck_ms}),
              LockWait::stuck);
    EXPECT_GE(GetTickCount64() - start, 4 * stuck_ms);
    ReleaseSRWLockExclusive(&lock);
}
