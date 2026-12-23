#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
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

// Bytes the stripes still hold back use up half of the usual error, the rest is for shared stripes.
TEST(LiveBytes, UnsharedFreesUseHalfTheUsualError) {
    constexpr int thread_count = static_cast<int>(LiveBytes::stripe_count);
    constexpr std::size_t large_size = std::size_t{64} * 1024 * 1024;
    constexpr std::size_t small_size = 1024;
    constexpr int frees_per_thread = 60;
    constexpr std::uint64_t freed_bytes =
        std::uint64_t{thread_count} * frees_per_thread * small_size;
    LiveBytes live_bytes;
    live_bytes.on_alloc(large_size);
    run_on_threads(thread_count, [&](int) {
        for (int block = 0; block < frees_per_thread; ++block) {
            live_bytes.on_free(small_size);
        }
    });
    live_bytes.on_alloc(large_size);
    const std::uint64_t real_peak = 2 * large_size - freed_bytes;
    EXPECT_GE(snapshot_of(live_bytes).peak_bytes, real_peak);
    EXPECT_LE(snapshot_of(live_bytes).peak_bytes, real_peak + LiveBytes::usual_peak_error / 2);
}

// More threads than stripes, so some of them share one.
TEST(LiveBytes, BlocksFreedByOtherThreadsStayExact) {
    constexpr int thread_count = 40;
    constexpr int blocks_per_thread = 50000;
    // Every fourth block shares the pending bytes.
    constexpr std::size_t block_size = LiveBytes::max_pending_bytes / 4;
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
    EXPECT_GE(snapshot_of(live_bytes).peak_bytes, total_bytes - LiveBytes::usual_peak_error);
    EXPECT_LE(snapshot_of(live_bytes).peak_bytes, total_bytes + LiveBytes::usual_peak_error);
}

TEST(LiveBytes, LargeBlockCountsOnceWhenThreadsShareStripe) {
    constexpr int thread_count = static_cast<int>(LiveBytes::stripe_count) + 1;
    constexpr std::size_t large_size = std::size_t{64} * 1024 * 1024;
    constexpr std::size_t small_size = 16;
    constexpr auto run_time = std::chrono::milliseconds(500);
    LiveBytes live_bytes;
    std::atomic<int> next_index{0};
    std::atomic<bool> stopped{false};
    // Stripes go round by first use, so the first and the last thread share one.
    run_on_threads(thread_count, [&](int index) {
        while (next_index != index) {
            std::this_thread::yield();
        }
        live_bytes.on_alloc(small_size);
        live_bytes.on_free(small_size);
        ++next_index;
        while (next_index != thread_count) {
            std::this_thread::yield();
        }
        if (index == 0) {
            const auto deadline = std::chrono::steady_clock::now() + run_time;
            while (std::chrono::steady_clock::now() < deadline) {
                live_bytes.on_alloc(large_size);
                live_bytes.on_free(large_size);
            }
            stopped = true;
        } else if (index == thread_count - 1) {
            while (!stopped) {
                live_bytes.on_alloc(small_size);
                live_bytes.on_free(small_size);
            }
        }
    });
    EXPECT_EQ(snapshot_of(live_bytes).live_bytes, 0u);
    EXPECT_GE(snapshot_of(live_bytes).peak_bytes, large_size);
    EXPECT_LE(snapshot_of(live_bytes).peak_bytes, large_size + LiveBytes::usual_peak_error);
}
