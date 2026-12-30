#include <gtest/gtest.h>

#include <chrono>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/late_drops.h"
#include "test_allocator.h"

using mlt::core::AllocRecord;
using mlt::core::LateDrop;
using mlt::core::LateDropLog;
using mlt::core::LateDropState;
using mlt::test::fake_ptr;

namespace {

struct FakeRecords {
    bool erase(const void* ptr, AllocRecord& record) {
        const auto found = blocks.find(ptr);
        if (found == blocks.end()) {
            return false;
        }
        record = found->second;
        blocks.erase(found);
        return true;
    }

    void insert(const void* ptr, std::size_t size, const AllocRecord& record) {
        blocks[ptr] = record;
        blocks[ptr].size = size;
    }

    void apply_heap(const void* heap, LateDropState state) { heaps.emplace_back(heap, state); }

    std::unordered_map<const void*, AllocRecord> blocks;
    std::vector<std::pair<const void*, LateDropState>> heaps;
};

class LateDropLogTest : public ::testing::Test {
protected:
    LateDropLogTest() : slots_(8) { log.init(slots_.data(), slots_.size()); }

    // What the hooks do before they track a new block.
    void track(const void* ptr, std::size_t size, std::uint32_t stack_id) {
        log.apply(records, ptr);
        records.blocks[ptr] = {size, 0, stack_id};
    }

    void expect_block(const void* ptr, std::size_t size, std::uint32_t stack_id) {
        ASSERT_EQ(records.blocks.count(ptr), 1u);
        EXPECT_EQ(records.blocks[ptr].size, size);
        EXPECT_EQ(records.blocks[ptr].stack_id, stack_id);
    }

    LateDropLog log;
    FakeRecords records;

private:
    std::vector<LateDrop> slots_;
};

}  // namespace

TEST_F(LateDropLogTest, FreeDropsTheRecordOnce) {
    track(fake_ptr(1), 10, 1);
    track(fake_ptr(2), 20, 2);
    EXPECT_FALSE(log.has_open());
    log.add_free(fake_ptr(1));
    EXPECT_TRUE(log.has_open());
    // The address was given out again, so the old record goes and the new one stays.
    track(fake_ptr(1), 30, 3);
    EXPECT_FALSE(log.has_open());
    log.apply(records, nullptr);
    EXPECT_EQ(records.blocks.size(), 2u);
    expect_block(fake_ptr(1), 30, 3);
    expect_block(fake_ptr(2), 20, 2);
}

TEST_F(LateDropLogTest, ResizeMovesTheRecordAndKeepsItsStack) {
    track(fake_ptr(1), 10, 1);
    LateDrop* const drop = log.begin_resize(fake_ptr(1));
    ASSERT_NE(drop, nullptr);
    log.apply(records, nullptr);
    expect_block(fake_ptr(1), 10, 1);
    EXPECT_TRUE(log.has_open());
    log.end_resize(*drop, fake_ptr(2), 50);
    log.apply(records, nullptr);
    EXPECT_FALSE(log.has_open());
    EXPECT_EQ(records.blocks.size(), 1u);
    expect_block(fake_ptr(2), 50, 1);
}

TEST_F(LateDropLogTest, FailedResizeKeepsTheOldRecord) {
    track(fake_ptr(1), 10, 1);
    log.end_resize(*log.begin_resize(fake_ptr(1)), nullptr, 50);
    log.apply(records, nullptr);
    EXPECT_FALSE(log.has_open());
    expect_block(fake_ptr(1), 10, 1);
}

TEST_F(LateDropLogTest, ResizeOfAnUntrackedBlockAddsNoRecord) {
    log.end_resize(*log.begin_resize(fake_ptr(1)), fake_ptr(2), 50);
    log.apply(records, nullptr);
    EXPECT_TRUE(records.blocks.empty());
}

TEST_F(LateDropLogTest, OldAddressMayBeTrackedAgainWhileTheResizeRuns) {
    track(fake_ptr(1), 10, 1);
    LateDrop* const drop = log.begin_resize(fake_ptr(1));
    track(fake_ptr(1), 30, 3);
    log.end_resize(*drop, fake_ptr(2), 50);
    log.apply(records, nullptr);
    EXPECT_EQ(records.blocks.size(), 2u);
    expect_block(fake_ptr(1), 30, 3);
    expect_block(fake_ptr(2), 50, 1);
}

// An untracked block got the old address and was freed before the resize was finished.
TEST_F(LateDropLogTest, OldAddressMayBeFreedAgainWhileTheResizeRuns) {
    track(fake_ptr(1), 10, 1);
    LateDrop* const drop = log.begin_resize(fake_ptr(1));
    log.add_free(fake_ptr(1));
    log.apply(records, nullptr);
    log.end_resize(*drop, fake_ptr(2), 50);
    log.apply(records, nullptr);
    EXPECT_EQ(records.blocks.size(), 1u);
    expect_block(fake_ptr(2), 50, 1);
}

TEST_F(LateDropLogTest, ResizedBlockCanBeFreedLate) {
    track(fake_ptr(1), 10, 1);
    log.end_resize(*log.begin_resize(fake_ptr(1)), fake_ptr(2), 50);
    log.add_free(fake_ptr(2));
    log.apply(records, nullptr);
    EXPECT_TRUE(records.blocks.empty());
}

TEST_F(LateDropLogTest, OpenEntryDoesNotHoldBackLaterOnes) {
    track(fake_ptr(1), 10, 1);
    track(fake_ptr(2), 20, 2);
    LateDrop* const drop = log.begin_resize(fake_ptr(1));
    log.add_free(fake_ptr(2));
    log.apply(records, nullptr);
    EXPECT_EQ(records.blocks.count(fake_ptr(2)), 0u);
    track(fake_ptr(2), 40, 4);
    log.end_resize(*drop, nullptr, 0);
    log.apply(records, nullptr);
    expect_block(fake_ptr(2), 40, 4);
}

TEST_F(LateDropLogTest, AddsABlockAndPassesHeapsOn) {
    log.add_block(fake_ptr(1), 10, {99, 0, 1});
    log.add_heap(fake_ptr(2), LateDropState::heap_dying);
    log.add_heap(fake_ptr(3), LateDropState::heap_kept);
    log.apply(records, nullptr);
    log.apply(records, nullptr);
    expect_block(fake_ptr(1), 10, 1);
    ASSERT_EQ(records.heaps.size(), 2u);
    EXPECT_EQ(records.heaps[0], std::make_pair(fake_ptr(2), LateDropState::heap_dying));
    EXPECT_EQ(records.heaps[1], std::make_pair(fake_ptr(3), LateDropState::heap_kept));
}

TEST_F(LateDropLogTest, FullLogSaysSoAndKeepsWhatItHas) {
    for (std::size_t index = 0; index < 8; ++index) {
        track(fake_ptr(index + 1), 10, 1);
        log.add_free(fake_ptr(index + 1));
        EXPECT_FALSE(log.is_full());
    }
    track(fake_ptr(9), 90, 9);
    log.add_free(fake_ptr(9));
    EXPECT_TRUE(log.is_full());
    EXPECT_EQ(log.begin_resize(fake_ptr(9)), nullptr);
    log.apply(records, nullptr);
    EXPECT_EQ(records.blocks.size(), 1u);
    expect_block(fake_ptr(9), 90, 9);
}

// A thread that allocates and frees in a loop must not fill the log.
TEST_F(LateDropLogTest, BlockWithoutARecordIsFreedWithoutAnEntry) {
    for (int round = 0; round < 100; ++round) {
        log.add_alloc(fake_ptr(1));
        log.add_free(fake_ptr(1));
    }
    EXPECT_FALSE(log.has_open());
    EXPECT_FALSE(log.is_full());
    log.add_free(fake_ptr(1));
    EXPECT_TRUE(log.has_open());
}

// Another thread freed the block, and its address then got a record in each possible way.
TEST_F(LateDropLogTest, RecordAtTheAddressOfABlockWithoutOneIsStillDropped) {
    log.add_alloc(fake_ptr(1));
    EXPECT_TRUE(log.take_alloc(fake_ptr(1)));
    track(fake_ptr(1), 10, 1);
    log.add_free(fake_ptr(1));

    log.add_alloc(fake_ptr(2));
    log.add_block(fake_ptr(2), 20, {20, 0, 2});
    log.add_free(fake_ptr(2));

    track(fake_ptr(3), 30, 3);
    log.add_alloc(fake_ptr(4));
    log.end_resize(*log.begin_resize(fake_ptr(3)), fake_ptr(4), 40);
    log.add_free(fake_ptr(4));

    log.apply(records, nullptr);
    EXPECT_TRUE(records.blocks.empty());
}

TEST_F(LateDropLogTest, UnfinishedEntriesCanBeDroppedOnce) {
    track(fake_ptr(1), 10, 1);
    ASSERT_NE(log.begin_resize(fake_ptr(1)), nullptr);
    log.apply(records, nullptr);
    EXPECT_TRUE(log.has_open());
    log.drop_unfinished();
    EXPECT_FALSE(log.has_open());
    expect_block(fake_ptr(1), 10, 1);
    log.add_free(fake_ptr(1));
    EXPECT_TRUE(log.has_open());
    log.apply(records, nullptr);
    EXPECT_FALSE(log.has_open());
    EXPECT_TRUE(records.blocks.empty());
}

TEST_F(LateDropLogTest, SeveralResizesMayFinishInAnyOrder) {
    LateDrop* drops[3] = {};
    for (std::size_t index = 0; index < 3; ++index) {
        track(fake_ptr(index + 1), 10, static_cast<std::uint32_t>(index + 1));
        drops[index] = log.begin_resize(fake_ptr(index + 1));
    }
    log.apply(records, nullptr);
    for (const std::size_t index : {1, 2, 0}) {
        log.end_resize(*drops[index], fake_ptr(index + 11), 50);
        log.apply(records, nullptr);
        expect_block(fake_ptr(index + 11), 50, static_cast<std::uint32_t>(index + 1));
    }
    EXPECT_FALSE(log.has_open());
    EXPECT_EQ(records.blocks.size(), 3u);
}

// Reading the finished entries again would take 20 billion steps in the first two tests.
class LateDropCostTest : public ::testing::Test {
protected:
    static constexpr std::size_t entry_count = 200'000;

    LateDropCostTest() : slots_(entry_count + 101) {
        log.init(slots_.data(), slots_.size());
        log.begin_resize(fake_ptr(1));
        start_ = std::chrono::steady_clock::now();
    }

    ~LateDropCostTest() override {
        EXPECT_LT(std::chrono::steady_clock::now() - start_, std::chrono::seconds(4));
    }

    LateDropLog log;
    FakeRecords records;

private:
    std::vector<LateDrop> slots_;
    std::chrono::steady_clock::time_point start_;
};

TEST_F(LateDropCostTest, UnfinishedEntryDoesNotSlowDownEachCall) {
    for (std::size_t count = 0; count < entry_count; ++count) {
        log.add_free(fake_ptr(2));
        log.apply(records, nullptr);
    }
}

TEST_F(LateDropCostTest, UnfinishedEntryDoesNotSlowDownOneLongCall) {
    for (std::size_t count = 0; count < entry_count; ++count) {
        log.add_free(fake_ptr(2));
    }
    log.apply(records, nullptr);
}

// One for each thread that is inside a resize at the same time.
TEST_F(LateDropCostTest, ManyUnfinishedEntriesCostOneStepEach) {
    for (std::size_t index = 0; index < 100; ++index) {
        log.begin_resize(fake_ptr(index + 10));
    }
    for (std::size_t count = 0; count < entry_count / 2; ++count) {
        log.add_free(fake_ptr(2));
        log.apply(records, nullptr);
    }
}

TEST(LateDropLog, WithoutMemoryEveryChangeIsMissed) {
    LateDropLog log;
    log.init(nullptr, 8);
    EXPECT_FALSE(log.is_full());
    log.add_free(fake_ptr(1));
    EXPECT_TRUE(log.is_full());
    EXPECT_FALSE(log.has_open());
}

TEST(LateDropLog, AppliesWhileThreadsKeepAdding) {
    constexpr std::size_t thread_count = 4;
    constexpr std::size_t frees_per_thread = 5000;
    std::vector<LateDrop> slots(thread_count * frees_per_thread);
    LateDropLog log;
    log.init(slots.data(), slots.size());
    FakeRecords records;
    for (std::size_t index = 0; index < slots.size(); ++index) {
        records.blocks[fake_ptr(index + 1)] = {10, 0, 1};
    }
    std::vector<std::thread> threads;
    for (std::size_t thread = 0; thread < thread_count; ++thread) {
        threads.emplace_back([&log, thread] {
            for (std::size_t index = 0; index < frees_per_thread; ++index) {
                log.add_free(fake_ptr(thread * frees_per_thread + index + 1));
            }
        });
    }
    for (int round = 0; round < 100; ++round) {
        log.apply(records, nullptr);
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    log.apply(records, nullptr);
    EXPECT_TRUE(records.blocks.empty());
    EXPECT_FALSE(log.has_open());
    EXPECT_FALSE(log.is_full());
}

TEST_F(LateDropLogTest, CountsTheBlocksWithoutARecord) {
    EXPECT_EQ(log.alloc_count(), 0u);
    log.add_alloc(fake_ptr(1));
    log.add_alloc(fake_ptr(2));
    log.add_alloc(fake_ptr(3));
    EXPECT_EQ(log.alloc_count(), 3u);
    log.add_free(fake_ptr(2));
    EXPECT_TRUE(log.take_alloc(fake_ptr(3)));
    EXPECT_EQ(log.alloc_count(), 1u);
    EXPECT_FALSE(log.has_open());
}
