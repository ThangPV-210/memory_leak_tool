#include <gtest/gtest.h>

#include <atomic>
#include <thread>
#include <vector>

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
        // Old bucket tables stay alive for lock-free readers.
        EXPECT_EQ(allocator.live_blocks, allocator.total_allocations);
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}

TEST(StackDepot, FindReturnsOnlyInternedStacks) {
    StackDepot depot;
    const void* frames[] = {fake_ptr(1), fake_ptr(2)};
    EXPECT_EQ(depot.find(frames, 2), invalid_stack_id);
    const std::uint32_t id = depot.intern(frames, 2);
    EXPECT_EQ(depot.find(frames, 2), id);
    EXPECT_EQ(depot.find(frames, 1), invalid_stack_id);
    EXPECT_EQ(depot.find(nullptr, 1), invalid_stack_id);
    EXPECT_EQ(depot.find(frames, 0), invalid_stack_id);
    EXPECT_EQ(depot.size(), 1u);
}

TEST(StackDepot, FindRunsAlongsideIntern) {
    constexpr std::uint32_t stack_count = 50000;
    constexpr int reader_count = 4;
    StackDepot depot;
    std::atomic<std::uint32_t> interned_count{0};
    std::atomic<int> mismatch_count{0};
    std::vector<std::thread> readers;
    for (int reader = 0; reader < reader_count; ++reader) {
        readers.emplace_back([&] {
            std::uint32_t known_count = 0;
            while (known_count < stack_count) {
                known_count = interned_count.load();
                // The newest ids race with growth, so check those and one older stack.
                for (const std::uint32_t index : {known_count - 1, known_count / 2, known_count}) {
                    if (index >= stack_count) {
                        continue;
                    }
                    const void* frames[] = {fake_ptr(index), fake_ptr(index + 1)};
                    const std::uint32_t id = depot.find(frames, 2);
                    const bool may_be_missing = index >= known_count;
                    if (id != index + 1 && !(may_be_missing && id == invalid_stack_id)) {
                        ++mismatch_count;
                        continue;
                    }
                    if (id == invalid_stack_id) {
                        continue;
                    }
                    const StackView view = depot.get(id);
                    if (view.depth != 2 || view.frames[0] != frames[0] ||
                        view.frames[1] != frames[1]) {
                        ++mismatch_count;
                    }
                }
            }
        });
    }
    for (std::uint32_t index = 0; index < stack_count; ++index) {
        const void* frames[] = {fake_ptr(index), fake_ptr(index + 1)};
        depot.intern(frames, 2);
        interned_count.store(index + 1);
    }
    for (std::thread& reader : readers) {
        reader.join();
    }
    EXPECT_EQ(mismatch_count, 0);
    EXPECT_EQ(depot.size(), stack_count);
}

TEST(StackDepot, KeepsTheStepsOfANewStack) {
    StackDepot depot;
    const void* frames[] = {fake_ptr(1), fake_ptr(2), fake_ptr(3), fake_ptr(4), fake_ptr(5)};
    const std::uint16_t steps[] = {10, 20, 30, 40, 0xfffe};
    const std::uint16_t other_steps[] = {1, 1, 1, 1, 1};
    const std::uint32_t id = depot.intern(frames, 5, steps);
    const std::uint32_t plain_id = depot.intern(frames, 4);
    EXPECT_EQ(depot.intern(frames, 5, other_steps), id);
    EXPECT_EQ(depot.intern(frames, 4, other_steps), plain_id);

    const StackView view = depot.get(id);
    ASSERT_NE(view.steps, nullptr);
    for (std::uint32_t index = 0; index < 5; ++index) {
        EXPECT_EQ(view.frames[index], frames[index]);
        EXPECT_EQ(view.steps[index], steps[index]);
    }
    EXPECT_EQ(depot.get(plain_id).steps, nullptr);
}

TEST(StackDepot, StepsNeverOverlapOtherStacks) {
    constexpr std::uint32_t stack_count = 2000;
    StackDepot depot;
    for (std::uint32_t index = 0; index < stack_count; ++index) {
        const std::uint32_t depth = index % 9 + 1;
        const void* frames[9];
        std::uint16_t steps[9];
        for (std::uint32_t frame = 0; frame < depth; ++frame) {
            frames[frame] = fake_ptr(index * 9 + frame);
            steps[frame] = static_cast<std::uint16_t>(index + frame);
        }
        ASSERT_EQ(depot.intern(frames, depth, index % 3 == 0 ? nullptr : steps), index + 1);
    }
    for (std::uint32_t index = 0; index < stack_count; ++index) {
        const StackView view = depot.get(index + 1);
        ASSERT_EQ(view.depth, index % 9 + 1);
        ASSERT_EQ(view.steps == nullptr, index % 3 == 0);
        for (std::uint32_t frame = 0; frame < view.depth; ++frame) {
            ASSERT_EQ(view.frames[frame], fake_ptr(index * 9 + frame));
            if (view.steps != nullptr) {
                ASSERT_EQ(view.steps[frame], static_cast<std::uint16_t>(index + frame));
            }
        }
    }
}
