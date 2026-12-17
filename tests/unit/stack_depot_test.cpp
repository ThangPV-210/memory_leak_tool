#include <gtest/gtest.h>

#include "core/stack_depot.h"
#include "test_allocator.h"

using mlt::core::invalid_stack_id;
using mlt::core::max_stack_depth;
using mlt::core::StackDepot;
using mlt::core::StackView;
using mlt::test::CountingAllocator;
using mlt::test::fake_ptr;

TEST(StackDepot, SameFramesGiveSameId) {
    StackDepot depot;
    const void* first_copy[] = {fake_ptr(1), fake_ptr(2), fake_ptr(3)};
    const void* second_copy[] = {fake_ptr(1), fake_ptr(2), fake_ptr(3)};
    const std::uint32_t first_id = depot.intern(first_copy, 3);
    EXPECT_NE(first_id, invalid_stack_id);
    EXPECT_EQ(depot.intern(second_copy, 3), first_id);
    EXPECT_EQ(depot.size(), 1u);
}

TEST(StackDepot, DifferentFramesGiveDifferentIds) {
    StackDepot depot;
    const void* forward_frames[] = {fake_ptr(1), fake_ptr(2)};
    const void* reversed_frames[] = {fake_ptr(2), fake_ptr(1)};
    const std::uint32_t forward_id = depot.intern(forward_frames, 2);
    const std::uint32_t reversed_id = depot.intern(reversed_frames, 2);
    EXPECT_NE(forward_id, invalid_stack_id);
    EXPECT_NE(reversed_id, invalid_stack_id);
    EXPECT_NE(forward_id, reversed_id);
    EXPECT_EQ(depot.size(), 2u);
}

TEST(StackDepot, PrefixIsDistinctStack) {
    StackDepot depot;
    const void* frames[] = {fake_ptr(1), fake_ptr(2), fake_ptr(3)};
    const std::uint32_t full_id = depot.intern(frames, 3);
    const std::uint32_t prefix_id = depot.intern(frames, 2);
    EXPECT_NE(full_id, prefix_id);
    EXPECT_EQ(depot.get(prefix_id).depth, 2u);
}

TEST(StackDepot, GetReturnsStoredFrames) {
    StackDepot depot;
    const void* frames[] = {fake_ptr(7), fake_ptr(8), fake_ptr(9)};
    const std::uint32_t id = depot.intern(frames, 3);
    const StackView view = depot.get(id);
    ASSERT_EQ(view.depth, 3u);
    ASSERT_NE(view.frames, nullptr);
    for (std::uint32_t index = 0; index < 3; ++index) {
        EXPECT_EQ(view.frames[index], frames[index]);
    }
}

TEST(StackDepot, RejectsEmptyAndTooDeepStacks) {
    StackDepot depot;
    const void* frames[max_stack_depth + 1] = {};
    for (std::uint32_t index = 0; index <= max_stack_depth; ++index) {
        frames[index] = fake_ptr(index);
    }
    EXPECT_EQ(depot.intern(nullptr, 1), invalid_stack_id);
    EXPECT_EQ(depot.intern(frames, 0), invalid_stack_id);
    EXPECT_EQ(depot.intern(frames, max_stack_depth + 1), invalid_stack_id);
    EXPECT_NE(depot.intern(frames, max_stack_depth), invalid_stack_id);
    EXPECT_EQ(depot.size(), 1u);
}

TEST(StackDepot, GetInvalidIdReturnsEmptyView) {
    StackDepot depot;
    const void* frames[] = {fake_ptr(1)};
    const std::uint32_t id = depot.intern(frames, 1);
    for (const std::uint32_t bad_id : {invalid_stack_id, id + 1}) {
        const StackView view = depot.get(bad_id);
        EXPECT_EQ(view.frames, nullptr);
        EXPECT_EQ(view.depth, 0u);
    }
}

TEST(StackDepot, GrowKeepsEveryStack) {
    constexpr std::uint32_t stack_count = 5000;
    StackDepot depot;
    for (std::uint32_t index = 0; index < stack_count; ++index) {
        const void* frames[] = {fake_ptr(index), fake_ptr(index + 1)};
        ASSERT_EQ(depot.intern(frames, 2), index + 1);
    }
    EXPECT_EQ(depot.size(), stack_count);
    for (std::uint32_t index = 0; index < stack_count; ++index) {
        const void* frames[] = {fake_ptr(index), fake_ptr(index + 1)};
        ASSERT_EQ(depot.intern(frames, 2), index + 1);
        const StackView view = depot.get(index + 1);
        ASSERT_EQ(view.depth, 2u);
        EXPECT_EQ(view.frames[0], frames[0]);
        EXPECT_EQ(view.frames[1], frames[1]);
    }
    EXPECT_EQ(depot.size(), stack_count);
}

TEST(StackDepot, AllocationFailureReturnsInvalidId) {
    CountingAllocator allocator;
    StackDepot depot(allocator.raw());
    const void* frames[] = {fake_ptr(1), fake_ptr(2)};
    allocator.should_fail = true;
    EXPECT_EQ(depot.intern(frames, 2), invalid_stack_id);
    EXPECT_EQ(depot.size(), 0u);

    allocator.should_fail = false;
    const std::uint32_t id = depot.intern(frames, 2);
    EXPECT_NE(id, invalid_stack_id);
    EXPECT_EQ(depot.get(id).depth, 2u);
}

TEST(StackDepot, UsesAllocatorAndFreesEverything) {
    CountingAllocator allocator;
    {
        StackDepot depot(allocator.raw());
        EXPECT_EQ(allocator.total_allocations, 0u);
        for (std::uint32_t index = 0; index < 1000; ++index) {
            const void* frames[] = {fake_ptr(index), fake_ptr(index + 1), fake_ptr(index + 2)};
            ASSERT_NE(depot.intern(frames, 3), invalid_stack_id);
        }
        EXPECT_GT(allocator.total_allocations, 3u);
        EXPECT_EQ(allocator.live_blocks, 3u);
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}
