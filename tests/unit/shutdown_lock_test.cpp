#include "runtime/shutdown_lock.h"

#include <gtest/gtest.h>

#include <cstdint>

using mlt::runtime::reclaim_lock;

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
