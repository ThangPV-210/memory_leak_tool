#include "core/stack_totals.h"

#include <gtest/gtest.h>

#include "test_allocator.h"

using mlt::core::StackTotals;
using mlt::test::CountingAllocator;

TEST(StackTotals, StartClearsTheCountsAndKeepsWhatWasSent) {
    CountingAllocator allocator;
    {
        StackTotals totals(allocator.raw());
        ASSERT_TRUE(totals.start(5));
        totals.add(0, 8);
        totals.add(5, 16);
        totals.add(5, 24);
        EXPECT_EQ(totals[0].blocks, 1u);
        EXPECT_EQ(totals[5].blocks, 2u);
        EXPECT_EQ(totals[5].bytes, 40u);
        EXPECT_FALSE(totals.has_missed());
        totals[5].is_sent = true;

        // Large enough to need more room.
        ASSERT_TRUE(totals.start(100'000));
        EXPECT_EQ(totals[5].blocks, 0u);
        EXPECT_EQ(totals[5].bytes, 0u);
        EXPECT_TRUE(totals[5].is_sent);
        EXPECT_FALSE(totals[6].is_sent);
        totals.add(100'000, 1);
        // A stack that is new since start.
        totals.add(100'001, 1);
        EXPECT_FALSE(totals.has_missed());
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}

TEST(StackTotals, TellsWhenAStackHadNoRoom) {
    CountingAllocator allocator;
    StackTotals totals(allocator.raw());
    ASSERT_TRUE(totals.start(1));
    allocator.should_fail = true;
    EXPECT_FALSE(totals.start(1'000'000));
    totals.add(1, 1);
    EXPECT_FALSE(totals.has_missed());
    totals.add(1'000'000, 1);
    EXPECT_TRUE(totals.has_missed());
    allocator.should_fail = false;
    EXPECT_TRUE(totals.start(1'000'000));
    EXPECT_FALSE(totals.has_missed());
}
