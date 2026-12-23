#include <gtest/gtest.h>

#include "runtime/registry.h"

using mlt::core::StatsSnapshot;
using mlt::runtime::stats_snapshot;
using mlt::runtime::track_block;
using mlt::runtime::untrack_block;

TEST(Registry, ReplacedRecordAndFreeLeaveTheTotals) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    int block = 0;
    ASSERT_TRUE(track_block(&block, 1000, 0));
    // The same address again: the first block was freed out of sight.
    ASSERT_TRUE(track_block(&block, 300, 0));
    const StatsSnapshot replaced = stats_snapshot();
    EXPECT_EQ(replaced.total_allocs, 2u);
    EXPECT_EQ(replaced.total_frees, 1u);
    EXPECT_EQ(replaced.live_blocks, 1u);
    EXPECT_EQ(replaced.live_bytes, 300u);
    EXPECT_EQ(replaced.peak_bytes, 1000u);

    ASSERT_TRUE(untrack_block(&block));
    const StatsSnapshot released = stats_snapshot();
    EXPECT_EQ(released.total_frees, 2u);
    EXPECT_EQ(released.live_blocks, 0u);
    EXPECT_EQ(released.live_bytes, 0u);
}
