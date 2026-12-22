#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

// Padding from alignas is intended.
#pragma warning(push)
#pragma warning(disable : 4324)

namespace mlt::core {

// Bucket i counts sizes in (2^(i-1), 2^i]; bucket 0 holds sizes 0 and 1.
constexpr std::size_t size_bucket_count = 65;

struct StatsSnapshot {
    std::uint64_t total_allocs;
    std::uint64_t total_frees;
    std::uint64_t live_blocks;
    std::uint64_t live_bytes;
    std::uint64_t peak_bytes;  // Off by at most LiveBytes::peak_error_limit.
    std::uint64_t size_histogram[size_bucket_count];
};

// Plain counters for one shard; the shard's lock guards them.
class BlockCounters {
public:
    void on_alloc(std::size_t size);
    void on_free() { ++total_frees_; }
    void add_to(StatsSnapshot& snapshot) const;

    static std::size_t size_bucket(std::size_t size);

private:
    std::uint64_t total_frees_ = 0;
    std::uint64_t size_histogram_[size_bucket_count]{};
};

// Running total of live bytes. Each thread collects its changes in a stripe and shares them late,
// so threads do not fight over one counter: live bytes stay exact, the peak becomes approximate.
class LiveBytes {
public:
    static constexpr std::size_t stripe_count = 16;
    static constexpr std::int64_t max_pending_bytes = 32 * 1024;
    // Twice what the stripes hold back, as threads sharing a stripe can count a block twice.
    static constexpr std::uint64_t peak_error_limit = 2 * stripe_count * max_pending_bytes;

    void on_alloc(std::size_t size);
    void on_free(std::size_t size);
    void add_to(StatsSnapshot& snapshot) const;

private:
    struct alignas(64) Stripe {
        std::atomic<std::int64_t> pending_bytes{0};
        std::atomic<std::int64_t> peak_bytes{0};
    };

    static std::size_t thread_stripe();
    static void raise_peak(Stripe& stripe, std::int64_t live_bytes);
    void share_pending(Stripe& stripe);

    alignas(64) std::atomic<std::int64_t> shared_bytes_{0};
    Stripe stripes_[stripe_count];
};

}  // namespace mlt::core

#pragma warning(pop)
