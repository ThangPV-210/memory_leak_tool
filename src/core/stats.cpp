#include "core/stats.h"

#include <intrin.h>

namespace mlt::core {

namespace {

constexpr auto relaxed = std::memory_order_relaxed;

}  // namespace

std::size_t Stats::size_bucket(std::size_t size) {
    if (size <= 1) {
        return 0;
    }
    unsigned long highest_bit = 0;
    _BitScanReverse64(&highest_bit, size - 1);
    return static_cast<std::size_t>(highest_bit) + 1;
}

void Stats::on_alloc(std::size_t size) {
    total_allocs_.fetch_add(1, relaxed);
    live_blocks_.fetch_add(1, relaxed);
    const std::uint64_t live_bytes = live_bytes_.fetch_add(size, relaxed) + size;
    std::uint64_t peak_bytes = peak_bytes_.load(relaxed);
    // Retry only while the stored peak is still smaller.
    while (live_bytes > peak_bytes &&
           !peak_bytes_.compare_exchange_weak(peak_bytes, live_bytes, relaxed)) {
    }
    size_histogram_[size_bucket(size)].fetch_add(1, relaxed);
}

void Stats::on_free(std::size_t size) {
    total_frees_.fetch_add(1, relaxed);
    live_blocks_.fetch_sub(1, relaxed);
    live_bytes_.fetch_sub(size, relaxed);
}

StatsSnapshot Stats::snapshot() const {
    StatsSnapshot result{};
    result.total_allocs = total_allocs_.load(relaxed);
    result.total_frees = total_frees_.load(relaxed);
    result.live_blocks = live_blocks_.load(relaxed);
    result.live_bytes = live_bytes_.load(relaxed);
    result.peak_bytes = peak_bytes_.load(relaxed);
    for (std::size_t bucket = 0; bucket < size_bucket_count; ++bucket) {
        result.size_histogram[bucket] = size_histogram_[bucket].load(relaxed);
    }
    return result;
}

}  // namespace mlt::core
