#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mlt::core {

// Bucket i counts sizes in (2^(i-1), 2^i]; bucket 0 holds sizes 0 and 1.
constexpr std::size_t size_bucket_count = 65;

struct StatsSnapshot {
    std::uint64_t total_allocs;
    std::uint64_t total_frees;
    std::uint64_t live_blocks;
    std::uint64_t live_bytes;
    std::uint64_t peak_bytes;
    std::uint64_t size_histogram[size_bucket_count];
};

// Lock-free counters; a snapshot is not one atomic view.
class Stats {
public:
    void on_alloc(std::size_t size);
    void on_free(std::size_t size);
    StatsSnapshot snapshot() const;

    static std::size_t size_bucket(std::size_t size);

private:
    std::atomic<std::uint64_t> total_allocs_{0};
    std::atomic<std::uint64_t> total_frees_{0};
    std::atomic<std::uint64_t> live_blocks_{0};
    std::atomic<std::uint64_t> live_bytes_{0};
    std::atomic<std::uint64_t> peak_bytes_{0};
    std::atomic<std::uint64_t> size_histogram_[size_bucket_count]{};
};

}  // namespace mlt::core
