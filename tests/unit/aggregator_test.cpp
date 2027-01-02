#include <gtest/gtest.h>

#include "core/aggregator.h"
#include "test_allocator.h"

using mlt::core::Aggregator;
using mlt::core::AllocRecord;
using mlt::core::LeakGroup;
using mlt::test::CountingAllocator;
using mlt::test::fake_ptr;

TEST(Aggregator, GroupsBlocksByStack) {
    Aggregator aggregator;
    ASSERT_TRUE(aggregator.reset(3));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {10, 1, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {20, 2, 2}));
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {30, 3, 1}));
    ASSERT_EQ(aggregator.group_count(), 2u);
    EXPECT_EQ(aggregator.total_blocks(), 3u);
    EXPECT_EQ(aggregator.total_bytes(), 60u);
    const LeakGroup& first = aggregator.group(0);
    EXPECT_EQ(first.stack_id, 1u);
    EXPECT_EQ(first.blocks, 2u);
    EXPECT_EQ(first.bytes, 40u);
}

TEST(Aggregator, SortsByBytesDescending) {
    Aggregator aggregator;
    ASSERT_TRUE(aggregator.reset(3));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {10, 1, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {300, 2, 2}));
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {50, 3, 3}));
    aggregator.sort_by_bytes();
    ASSERT_EQ(aggregator.group_count(), 3u);
    EXPECT_EQ(aggregator.group(0).stack_id, 2u);
    EXPECT_EQ(aggregator.group(1).stack_id, 3u);
    EXPECT_EQ(aggregator.group(2).stack_id, 1u);
}

TEST(Aggregator, TieBreaksByBlocksThenStackId) {
    Aggregator aggregator;
    ASSERT_TRUE(aggregator.reset(4));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {64, 1, 4}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {32, 2, 3}));
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {32, 3, 3}));
    ASSERT_TRUE(aggregator.add(fake_ptr(4), {64, 4, 2}));
    aggregator.sort_by_bytes();
    ASSERT_EQ(aggregator.group_count(), 3u);
    EXPECT_EQ(aggregator.group(0).stack_id, 3u);
    EXPECT_EQ(aggregator.group(1).stack_id, 2u);
    EXPECT_EQ(aggregator.group(2).stack_id, 4u);
}

TEST(Aggregator, CountsGroupsByTotalBytes) {
    Aggregator aggregator;
    EXPECT_EQ(aggregator.count_at_least(0), 0u);
    ASSERT_TRUE(aggregator.reset(3));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {16, 1, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {20, 2, 2}));
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {20, 3, 2}));
    ASSERT_TRUE(aggregator.add(fake_ptr(4), {64, 4, 3}));
    EXPECT_EQ(aggregator.count_at_least(0), 3u);
    EXPECT_EQ(aggregator.count_at_least(16), 3u);
    EXPECT_EQ(aggregator.count_at_least(40), 2u);
    EXPECT_EQ(aggregator.count_at_least(41), 1u);
    EXPECT_EQ(aggregator.count_at_least(65), 0u);
}

TEST(Aggregator, TracksSizeRangeAndOldestSample) {
    Aggregator aggregator;
    ASSERT_TRUE(aggregator.reset(1));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {24, 9, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {8, 4, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {40, 6, 1}));
    ASSERT_EQ(aggregator.group_count(), 1u);
    const LeakGroup& group = aggregator.group(0);
    EXPECT_EQ(group.min_size, 8u);
    EXPECT_EQ(group.max_size, 40u);
    EXPECT_EQ(group.sample, fake_ptr(2));
    EXPECT_EQ(group.sample_seq, 4u);
}

TEST(Aggregator, AddAfterSortJoinsExistingGroup) {
    Aggregator aggregator;
    ASSERT_TRUE(aggregator.reset(2));
    ASSERT_TRUE(aggregator.add(fake_ptr(1), {10, 1, 1}));
    ASSERT_TRUE(aggregator.add(fake_ptr(2), {100, 2, 2}));
    aggregator.sort_by_bytes();
    ASSERT_TRUE(aggregator.add(fake_ptr(3), {5, 3, 1}));
    ASSERT_EQ(aggregator.group_count(), 2u);
    EXPECT_EQ(aggregator.group(1).stack_id, 1u);
    EXPECT_EQ(aggregator.group(1).blocks, 2u);
    EXPECT_EQ(aggregator.group(1).bytes, 15u);
}

TEST(Aggregator, RejectsStackIdOutOfRange) {
    Aggregator aggregator;
    EXPECT_FALSE(aggregator.add(fake_ptr(1), {10, 1, 0}));
    ASSERT_TRUE(aggregator.reset(2));
    EXPECT_TRUE(aggregator.add(fake_ptr(1), {10, 1, 0}));
    EXPECT_TRUE(aggregator.add(fake_ptr(2), {10, 2, 2}));
    EXPECT_FALSE(aggregator.add(fake_ptr(3), {10, 3, 3}));
    EXPECT_EQ(aggregator.group_count(), 2u);
    EXPECT_EQ(aggregator.total_blocks(), 2u);
}

TEST(Aggregator, ResetDropsGroupsAndFreesMemory) {
    CountingAllocator allocator;
    {
        Aggregator aggregator(allocator.raw());
        ASSERT_TRUE(aggregator.reset(2));
        ASSERT_TRUE(aggregator.add(fake_ptr(1), {10, 1, 1}));
        EXPECT_EQ(allocator.live_blocks, 2u);

        ASSERT_TRUE(aggregator.reset(5));
        EXPECT_EQ(aggregator.group_count(), 0u);
        EXPECT_EQ(aggregator.total_blocks(), 0u);
        EXPECT_EQ(aggregator.total_bytes(), 0u);
        EXPECT_EQ(allocator.live_blocks, 2u);

        allocator.should_fail = true;
        EXPECT_FALSE(aggregator.reset(1));
        EXPECT_EQ(allocator.live_blocks, 0u);
        EXPECT_FALSE(aggregator.add(fake_ptr(1), {10, 1, 0}));
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}

TEST(Aggregator, MovesGroupToAnotherList) {
    Aggregator source;
    Aggregator target;
    ASSERT_TRUE(source.reset(3));
    ASSERT_TRUE(target.reset(3));
    ASSERT_TRUE(source.add(fake_ptr(1), {10, 5, 1}));
    ASSERT_TRUE(source.add(fake_ptr(2), {20, 6, 2}));
    ASSERT_TRUE(source.add(fake_ptr(3), {30, 3, 1}));
    ASSERT_TRUE(target.add(fake_ptr(4), {40, 4, 1}));
    source.move_group(0, target);

    ASSERT_EQ(target.group_count(), 1u);
    const LeakGroup& moved = target.group(0);
    EXPECT_EQ(moved.blocks, 3u);
    EXPECT_EQ(moved.bytes, 80u);
    EXPECT_EQ(moved.min_size, 10u);
    EXPECT_EQ(moved.max_size, 40u);
    EXPECT_EQ(moved.sample, fake_ptr(3));
    EXPECT_EQ(target.total_blocks(), 3u);
    EXPECT_EQ(target.total_bytes(), 80u);

    // The last group took the free place, and new blocks still find both stacks.
    ASSERT_EQ(source.group_count(), 1u);
    EXPECT_EQ(source.group(0).stack_id, 2u);
    EXPECT_EQ(source.total_bytes(), 20u);
    ASSERT_TRUE(source.add(fake_ptr(5), {7, 7, 2}));
    ASSERT_TRUE(source.add(fake_ptr(6), {8, 8, 1}));
    EXPECT_EQ(source.group_count(), 2u);
    EXPECT_EQ(source.group(0).blocks, 2u);
}
