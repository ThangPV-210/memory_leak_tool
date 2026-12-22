#include <gtest/gtest.h>

#include <cstdint>
#include <thread>
#include <vector>

#include "core/stats.h"

using mlt::core::BlockCounters;
using mlt::core::LiveBytes;
using mlt::core::size_bucket_count;
using mlt::core::StatsSnapshot;

template <class Source>
StatsSnapshot snapshot_of(const Source& source) {
    StatsSnapshot snapshot{};
    source.add_to(snapshot);
    return snapshot;
}

template <class Work>
void run_on_threads(int thread_count, Work work) {
    std::vector<std::thread> workers;
    for (int index = 0; index < thread_count; ++index) {
        workers.emplace_back(work, index);
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
}

TEST(BlockCounters, SnapshotAddsUpShards) {
    BlockCounters first_shard;
    BlockCounters second_shard;
    first_shard.on_alloc(100);
    first_shard.on_alloc(50);
    second_shard.on_alloc(7);
    first_shard.on_free();
    StatsSnapshot snapshot{};
    first_shard.add_to(snapshot);
    second_shard.add_to(snapshot);
    EXPECT_EQ(snapshot.total_allocs, 3u);
    EXPECT_EQ(snapshot.total_frees, 1u);
    EXPECT_EQ(snapshot.live_blocks, 2u);
}

TEST(BlockCounters, SizeBucketBoundaries) {
    EXPECT_EQ(BlockCounters::size_bucket(0), 0u);
    EXPECT_EQ(BlockCounters::size_bucket(1), 0u);
    EXPECT_EQ(BlockCounters::size_bucket(2), 1u);
    EXPECT_EQ(BlockCounters::size_bucket(3), 2u);
    EXPECT_EQ(BlockCounters::size_bucket(4), 2u);
    EXPECT_EQ(BlockCounters::size_bucket(16), 4u);
    EXPECT_EQ(BlockCounters::size_bucket(17), 5u);
    EXPECT_EQ(BlockCounters::size_bucket(SIZE_MAX), size_bucket_count - 1);
}

TEST(BlockCounters, HistogramCountsAllocationsOnly) {
    BlockCounters counters;
    counters.on_alloc(1);
    counters.on_alloc(16);
    counters.on_alloc(17);
    counters.on_free();
    const StatsSnapshot snapshot = snapshot_of(counters);
    std::uint64_t histogram_total = 0;
    for (std::size_t bucket = 0; bucket < size_bucket_count; ++bucket) {
        histogram_total += snapshot.size_histogram[bucket];
    }
    EXPECT_EQ(histogram_total, 3u);
    EXPECT_EQ(snapshot.size_histogram[0], 1u);
    EXPECT_EQ(snapshot.size_histogram[4], 1u);
    EXPECT_EQ(snapshot.size_histogram[5], 1u);
}

TEST(LiveBytes, OneThreadGetsExactPeak) {
    LiveBytes live_bytes;
    live_bytes.on_alloc(300);
    live_bytes.on_alloc(200);
    live_bytes.on_free(300);
    live_bytes.on_alloc(100);
    EXPECT_EQ(snapshot_of(live_bytes).live_bytes, 300u);
    EXPECT_EQ(snapshot_of(live_bytes).peak_bytes, 500u);

    // Large enough to go through the shared total.
    constexpr std::size_t large_size = 10 * LiveBytes::max_pending_bytes;
    live_bytes.on_alloc(large_size);
    live_bytes.on_free(large_size);
    live_bytes.on_free(300);
    EXPECT_EQ(snapshot_of(live_bytes).live_bytes, 0u);
    EXPECT_EQ(snapshot_of(live_bytes).peak_bytes, large_size + 300);
}

TEST(LiveBytes, BlocksFreedByOtherThreadsStayExact) {
    constexpr int thread_count = 8;
    constexpr int blocks_per_thread = 50000;
    constexpr std::size_t block_size = 100;
    LiveBytes live_bytes;
    const auto allocate = [&](int) {
        for (int block = 0; block < blocks_per_thread; ++block) {
            live_bytes.on_alloc(block_size);
        }
    };
    const auto release = [&](int) {
        for (int block = 0; block < blocks_per_thread; ++block) {
            live_bytes.on_free(block_size);
        }
    };
    constexpr std::uint64_t total_bytes =
        std::uint64_t{thread_count} * blocks_per_thread * block_size;
    run_on_threads(thread_count, allocate);
    EXPECT_EQ(snapshot_of(live_bytes).live_bytes, total_bytes);
    run_on_threads(thread_count, release);
    EXPECT_EQ(snapshot_of(live_bytes).live_bytes, 0u);
    EXPECT_GE(snapshot_of(live_bytes).peak_bytes, total_bytes - LiveBytes::peak_error_limit);
    EXPECT_LE(snapshot_of(live_bytes).peak_bytes, total_bytes + LiveBytes::peak_error_limit);
}
