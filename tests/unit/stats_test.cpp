#include <gtest/gtest.h>

#include <cstdint>
#include <thread>
#include <vector>

#include "core/stats.h"

using mlt::core::size_bucket_count;
using mlt::core::Stats;
using mlt::core::StatsSnapshot;

TEST(Stats, CountsAllocsAndFrees) {
    Stats stats;
    stats.on_alloc(100);
    stats.on_alloc(50);
    stats.on_free(100);
    const StatsSnapshot snapshot = stats.snapshot();
    EXPECT_EQ(snapshot.total_allocs, 2u);
    EXPECT_EQ(snapshot.total_frees, 1u);
    EXPECT_EQ(snapshot.live_blocks, 1u);
    EXPECT_EQ(snapshot.live_bytes, 50u);
}

TEST(Stats, PeakKeepsMaximumLiveBytes) {
    Stats stats;
    stats.on_alloc(300);
    stats.on_alloc(200);
    stats.on_free(300);
    stats.on_alloc(100);
    const StatsSnapshot snapshot = stats.snapshot();
    EXPECT_EQ(snapshot.live_bytes, 300u);
    EXPECT_EQ(snapshot.peak_bytes, 500u);
}

TEST(Stats, SizeBucketBoundaries) {
    EXPECT_EQ(Stats::size_bucket(0), 0u);
    EXPECT_EQ(Stats::size_bucket(1), 0u);
    EXPECT_EQ(Stats::size_bucket(2), 1u);
    EXPECT_EQ(Stats::size_bucket(3), 2u);
    EXPECT_EQ(Stats::size_bucket(4), 2u);
    EXPECT_EQ(Stats::size_bucket(16), 4u);
    EXPECT_EQ(Stats::size_bucket(17), 5u);
    EXPECT_EQ(Stats::size_bucket(SIZE_MAX), size_bucket_count - 1);
}

TEST(Stats, HistogramCountsAllocationsOnly) {
    Stats stats;
    stats.on_alloc(1);
    stats.on_alloc(16);
    stats.on_alloc(17);
    stats.on_free(17);
    const StatsSnapshot snapshot = stats.snapshot();
    std::uint64_t histogram_total = 0;
    for (std::size_t bucket = 0; bucket < size_bucket_count; ++bucket) {
        histogram_total += snapshot.size_histogram[bucket];
    }
    EXPECT_EQ(histogram_total, 3u);
    EXPECT_EQ(snapshot.size_histogram[0], 1u);
    EXPECT_EQ(snapshot.size_histogram[4], 1u);
    EXPECT_EQ(snapshot.size_histogram[5], 1u);
}

TEST(Stats, ConcurrentUpdatesAreExact) {
    constexpr int thread_count = 8;
    constexpr int rounds_per_thread = 100000;
    constexpr std::size_t block_size = 16;
    Stats stats;
    std::vector<std::thread> workers;
    for (int worker = 0; worker < thread_count; ++worker) {
        workers.emplace_back([&stats] {
            for (int round = 0; round < rounds_per_thread; ++round) {
                stats.on_alloc(block_size);
                stats.on_free(block_size);
            }
        });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    const StatsSnapshot snapshot = stats.snapshot();
    constexpr std::uint64_t expected_count = std::uint64_t{thread_count} * rounds_per_thread;
    EXPECT_EQ(snapshot.total_allocs, expected_count);
    EXPECT_EQ(snapshot.total_frees, expected_count);
    EXPECT_EQ(snapshot.live_blocks, 0u);
    EXPECT_EQ(snapshot.live_bytes, 0u);
    EXPECT_GE(snapshot.peak_bytes, block_size);
    EXPECT_LE(snapshot.peak_bytes, std::uint64_t{thread_count} * block_size);
    EXPECT_EQ(snapshot.size_histogram[Stats::size_bucket(block_size)], expected_count);
}
