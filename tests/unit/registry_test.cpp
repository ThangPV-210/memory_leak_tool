#include "runtime/registry.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <set>
#include <thread>

using mlt::core::AllocRecord;
using mlt::core::StatsSnapshot;
using mlt::runtime::scan_blocks;
using mlt::runtime::scan_stats;
using mlt::runtime::ScanResult;
using mlt::runtime::stats_snapshot;
using mlt::runtime::track_block;
using mlt::runtime::untrack_block;

namespace {

constexpr std::size_t block_count = 512;
constexpr auto test_time_limit = std::chrono::seconds(10);

// The registry only stores addresses, so the blocks need no memory.
const void* block_at(std::size_t index) {
    return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(index + 1) * 16);
}

void track_all_blocks() {
    for (std::size_t index = 0; index < block_count; ++index) {
        ASSERT_TRUE(track_block(block_at(index), 1, 0));
    }
}

void untrack_all_blocks() {
    for (std::size_t index = 0; index < block_count; ++index) {
        EXPECT_TRUE(untrack_block(block_at(index)));
    }
}

using SeenBlocks = std::multiset<const void*>;

void remember_block(const void* ptr, const AllocRecord&, void* context) {
    static_cast<SeenBlocks*>(context)->insert(ptr);
}

double milliseconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
}

// Holds one shard lock exclusively, as a suspended malloc would.
class ShardHolder {
public:
    ShardHolder() : thread_([this] { mlt::runtime::untrack_blocks(&hold_first, this); }) {
        held_.get_future().wait();
    }
    ~ShardHolder() {
        release();
        thread_.join();
    }

    void release() {
        if (!was_released_) {
            was_released_ = true;
            released_.set_value();
        }
    }

private:
    static bool hold_first(const AllocRecord&, void* context) {
        auto& holder = *static_cast<ShardHolder*>(context);
        if (!holder.has_held_) {
            holder.has_held_ = true;
            holder.held_.set_value();
            holder.released_.get_future().wait();
        }
        return false;
    }

    bool has_held_ = false;
    bool was_released_ = false;
    std::promise<void> held_;
    std::promise<void> released_;
    std::thread thread_;
};

}  // namespace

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

TEST(Registry, RemembersOnlyFreedBlocks) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    const int dropped = 0;
    const int freed = 0;
    mlt::core::FreedBlock found{};
    AllocRecord removed{};
    ASSERT_TRUE(track_block(&dropped, 10, 1));
    ASSERT_TRUE(untrack_block(&dropped));
    EXPECT_FALSE(mlt::runtime::find_freed_block(&dropped, found));
    EXPECT_FALSE(mlt::runtime::untrack_freed_block(&freed, 3, removed));
    EXPECT_FALSE(mlt::runtime::find_freed_block(&freed, found));

    ASSERT_TRUE(track_block(&freed, 20, 2));
    ASSERT_TRUE(mlt::runtime::untrack_freed_block(&freed, 3, removed));
    EXPECT_EQ(removed.size, 20u);
    ASSERT_TRUE(mlt::runtime::find_freed_block(&freed, found));
    EXPECT_EQ(found.size, 20u);
    EXPECT_EQ(found.alloc_stack_id, 2u);
    EXPECT_EQ(found.free_stack_id, 3u);
    mlt::runtime::forget_freed_block(&freed);
    EXPECT_FALSE(mlt::runtime::find_freed_block(&freed, found));
}

// A thread killed at exit may hold the lock forever, so the search must end without it.
TEST(Registry, FreedBlockSearchGivesUpOnAHeldShard) {
    const auto count_found = [] {
        std::size_t found_count = 0;
        for (std::size_t index = 0; index < block_count; ++index) {
            mlt::core::FreedBlock found{};
            found_count += mlt::runtime::find_freed_block(block_at(index), found) ? 1 : 0;
        }
        return found_count;
    };
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    for (std::size_t index = 0; index < block_count; ++index) {
        AllocRecord removed{};
        ASSERT_TRUE(mlt::runtime::untrack_freed_block(block_at(index), 0, removed));
    }
    const std::size_t remembered_count = count_found();
    track_all_blocks();
    ShardHolder holder;
    const std::size_t reachable_count = count_found();
    EXPECT_GT(reachable_count, 0u);
    EXPECT_LT(reachable_count, remembered_count);
    holder.release();
}

TEST(RegistryDeathTest, FreedBlockSearchDoesNotWaitOnceALockIsLost) {
    const auto search_after_loss = [] {
        bool is_ready = mlt::runtime::init_registry();
        for (std::size_t index = 0; index < block_count; ++index) {
            AllocRecord removed{};
            is_ready = is_ready && track_block(block_at(index), 1, 0) &&
                       mlt::runtime::untrack_freed_block(block_at(index), 0, removed);
        }
        // The only record left, so the holder keeps the shard of this block.
        is_ready = is_ready && track_block(block_at(0), 1, 0);
        const ShardHolder holder;
        // Never taken back, so it must not reach the other tests.
        mlt::runtime::give_up_records();
        mlt::core::FreedBlock found{};
        bool finds_in_free_shard = false;
        for (std::size_t index = 1; index < block_count; ++index) {
            finds_in_free_shard |= mlt::runtime::find_freed_block(block_at(index), found);
        }
        bool finds_in_held_shard = false;
        const auto start = std::chrono::steady_clock::now();
        for (int count = 0; count < 100; ++count) {
            finds_in_held_shard |= mlt::runtime::find_freed_block(block_at(0), found);
        }
        const double elapsed_ms = milliseconds_since(start);
        std::fprintf(stderr, "ready %d, free shard %d, held shard %d, %.1f ms\n", is_ready,
                     finds_in_free_shard, finds_in_held_shard, elapsed_ms);
        const bool is_right =
            is_ready && finds_in_free_shard && !finds_in_held_shard && elapsed_ms < 1000;
        std::_Exit(is_right ? 0 : 1);
    };
    EXPECT_EXIT(search_after_loss(), testing::ExitedWithCode(0), "");
}

// One thread keeps a shard for longer than the limit, but its records change all the time.
TEST(Registry, ShardLockWhoseRecordsChangeIsNotStuck) {
    struct SlowSweep {
        std::promise<void> started;
        std::size_t erased = 0;
    };
    constexpr std::size_t crowded_count = 16384;
    // About 64 blocks lie in the first shard, so the sweep stays there for more than two seconds.
    constexpr std::size_t slow_count = 40;
    ASSERT_TRUE(mlt::runtime::init_registry());
    for (std::size_t index = 0; index < crowded_count; ++index) {
        ASSERT_TRUE(track_block(block_at(index), 1, 0));
    }
    SlowSweep sweep;
    std::thread sweeper([&sweep] {
        mlt::runtime::untrack_blocks(
            [](const AllocRecord&, void* context) {
                auto& current = *static_cast<SlowSweep*>(context);
                if (current.erased++ == 0) {
                    current.started.set_value();
                }
                if (current.erased <= slow_count) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(60));
                }
                return true;
            },
            &sweep);
    });
    sweep.started.get_future().wait();
    EXPECT_TRUE(mlt::runtime::wait_for_registry_locks());
    sweeper.join();
}

TEST(Registry, ShardLockThatNobodyReleasesIsStuck) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    {
        ShardHolder holder;
        auto wait = std::async(std::launch::async, &mlt::runtime::wait_for_registry_locks);
        EXPECT_EQ(wait.wait_for(test_time_limit), std::future_status::ready);
        // Lets a wait without a limit end, so the test fails instead of hanging.
        holder.release();
        EXPECT_FALSE(wait.get());
    }
    EXPECT_TRUE(mlt::runtime::wait_for_registry_locks());
    untrack_all_blocks();
}

TEST(RegistryScan, VisitsEveryBlockOnce) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    SeenBlocks seen;
    const std::atomic<bool> stop_requested{false};
    const ScanResult result = scan_blocks(&remember_block, &seen, stop_requested);
    EXPECT_TRUE(result.is_complete());
    EXPECT_FALSE(result.stopped_early);
    EXPECT_EQ(result.skipped_shards.count(), 0u);
    EXPECT_EQ(seen.size(), block_count);
    for (std::size_t index = 0; index < block_count; ++index) {
        EXPECT_EQ(seen.count(block_at(index)), 1u);
    }
    untrack_all_blocks();
}

TEST(RegistryScan, StopsBeforeTheNextShard) {
    struct StopAtFirstBlock {
        std::atomic<bool> stop_requested{false};
        std::size_t visited = 0;
    };
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    StopAtFirstBlock scan;
    const ScanResult result = scan_blocks(
        [](const void*, const AllocRecord&, void* context) {
            auto& current = *static_cast<StopAtFirstBlock*>(context);
            ++current.visited;
            current.stop_requested = true;
        },
        &scan, scan.stop_requested);
    EXPECT_TRUE(result.stopped_early);
    EXPECT_FALSE(result.is_complete());
    EXPECT_EQ(result.skipped_shards.count(), 0u);
    EXPECT_GE(scan.visited, 1u);
    // One shard holds about two of the blocks.
    EXPECT_LT(scan.visited, block_count / 8);
    untrack_all_blocks();
}

TEST(RegistryScan, SkipsAShardThatStaysLocked) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    const std::atomic<bool> stop_requested{false};
    SeenBlocks seen;
    {
        ShardHolder holder;
        auto scan = std::async(std::launch::async,
                               [&] { return scan_blocks(&remember_block, &seen, stop_requested); });
        EXPECT_EQ(scan.wait_for(test_time_limit), std::future_status::ready);
        // Lets a scan that waits for good end, so the test fails instead of hanging.
        holder.release();
        const ScanResult result = scan.get();
        EXPECT_EQ(result.skipped_shards.count(), 1u);
        EXPECT_FALSE(result.is_complete());
        EXPECT_FALSE(result.stopped_early);
    }
    EXPECT_LT(seen.size(), block_count);
    EXPECT_GT(seen.size(), block_count - block_count / 8);

    seen.clear();
    EXPECT_TRUE(scan_blocks(&remember_block, &seen, stop_requested).is_complete());
    EXPECT_EQ(seen.size(), block_count);
    untrack_all_blocks();
}

TEST(RegistryScanDeathTest, SaysThatRecordsAreLost) {
    const auto scan_after_loss = [] {
        const std::atomic<bool> stop_requested{false};
        SeenBlocks seen;
        const bool has_registry = mlt::runtime::init_registry();
        const bool was_complete =
            has_registry && scan_blocks(&remember_block, &seen, stop_requested).is_complete();
        // Never taken back, so it must not reach the other tests.
        mlt::runtime::give_up_records();
        const ScanResult result = scan_blocks(&remember_block, &seen, stop_requested);
        std::exit(was_complete && result.lost_records && !result.is_complete() ? 0 : 1);
    };
    EXPECT_EXIT(scan_after_loss(), testing::ExitedWithCode(0), "");
}

TEST(RegistryScan, WaitsForAShardThatIsReleasedInTime) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    const std::atomic<bool> stop_requested{false};
    SeenBlocks seen;
    ShardHolder holder;
    auto scan = std::async(std::launch::async, [&] {
        return scan_blocks(&remember_block, &seen, stop_requested, 10'000);
    });
    EXPECT_EQ(scan.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout);
    holder.release();
    EXPECT_TRUE(scan.get().is_complete());
    EXPECT_EQ(seen.size(), block_count);
    untrack_all_blocks();
}

TEST(RegistryScan, GivesEachBlockItsSizeAndStack) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    for (std::size_t index = 0; index < block_count; ++index) {
        ASSERT_TRUE(track_block(block_at(index), index + 100, static_cast<std::uint32_t>(index)));
    }
    std::map<const void*, AllocRecord> seen;
    const std::atomic<bool> stop_requested{false};
    scan_blocks(
        [](const void* ptr, const AllocRecord& record, void* context) {
            static_cast<std::map<const void*, AllocRecord>*>(context)->emplace(ptr, record);
        },
        &seen, stop_requested);
    ASSERT_EQ(seen.size(), block_count);
    for (std::size_t index = 0; index < block_count; ++index) {
        EXPECT_EQ(seen[block_at(index)].size, index + 100);
        EXPECT_EQ(seen[block_at(index)].stack_id, index);
    }
    untrack_all_blocks();
}

TEST(RegistryScan, WaitsAboutFiftyMillisecondsForAShardByDefault) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    const std::atomic<bool> stop_requested{false};
    SeenBlocks seen;
    ShardHolder holder;
    const auto start = std::chrono::steady_clock::now();
    EXPECT_EQ(scan_blocks(&remember_block, &seen, stop_requested).skipped_shards.count(), 1u);
    const double elapsed_ms = milliseconds_since(start);
    // GetTickCount64 moves in steps of about 16 ms.
    EXPECT_GE(elapsed_ms, 30);
    EXPECT_LT(elapsed_ms, 500);
    holder.release();
}

TEST(RegistryScan, StopsWaitingOnceTheWholeScanHasWaitedLongEnough) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    const std::atomic<bool> stop_requested{false};
    SeenBlocks seen;
    ShardHolder holder;
    auto scan = std::async(std::launch::async, [&] {
        return scan_blocks(&remember_block, &seen, stop_requested, 60'000, 100);
    });
    EXPECT_EQ(scan.wait_for(test_time_limit), std::future_status::ready);
    holder.release();
    // The other shards are still read, without waiting.
    EXPECT_EQ(scan.get().skipped_shards.count(), 1u);
    EXPECT_GT(seen.size(), block_count - block_count / 8);
}

TEST(RegistryScan, StopsWhileItWaitsForALock) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    track_all_blocks();
    std::atomic<bool> stop_requested{false};
    SeenBlocks seen;
    ShardHolder holder;
    auto scan = std::async(std::launch::async, [&] {
        return scan_blocks(&remember_block, &seen, stop_requested, 60'000, 60'000);
    });
    EXPECT_EQ(scan.wait_for(std::chrono::milliseconds(200)), std::future_status::timeout);
    stop_requested = true;
    EXPECT_EQ(scan.wait_for(test_time_limit), std::future_status::ready);
    holder.release();
    EXPECT_TRUE(scan.get().stopped_early);
}

TEST(RegistryScan, StatsMatchTheSnapshotAndSkipALockedShard) {
    ASSERT_TRUE(mlt::runtime::init_registry());
    const std::uint64_t allocs_before = stats_snapshot().total_allocs;
    track_all_blocks();
    const std::atomic<bool> stop_requested{false};
    StatsSnapshot scanned{};
    EXPECT_TRUE(scan_stats(scanned, stop_requested).is_complete());
    EXPECT_EQ(scanned.total_allocs, allocs_before + block_count);
    EXPECT_EQ(scanned.live_blocks, block_count);
    ShardHolder holder;
    const ScanResult result = scan_stats(scanned, stop_requested);
    EXPECT_EQ(result.skipped_shards.count(), 1u);
    EXPECT_LT(scanned.live_blocks, block_count);
    holder.release();
}
