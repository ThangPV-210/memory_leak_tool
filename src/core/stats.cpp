#include "core/stats.h"

#include <intrin.h>

#include <algorithm>

#include "core/thread_locals.h"

namespace mlt::core {

namespace {

constexpr auto relaxed = std::memory_order_relaxed;

}  // namespace

std::size_t BlockCounters::size_bucket(std::size_t size) {
    if (size <= 1) {
        return 0;
    }
    unsigned long highest_bit = 0;
    _BitScanReverse64(&highest_bit, size - 1);
    return static_cast<std::size_t>(highest_bit) + 1;
}

void BlockCounters::on_alloc(std::size_t size) { add_one(size_histogram_[size_bucket(size)]); }

std::uint64_t BlockCounters::change_count() const {
    std::uint64_t count = total_frees_.load(relaxed);
    for (const Counter& allocs : size_histogram_) {
        count += allocs.load(relaxed);
    }
    return count;
}

void BlockCounters::add_to(StatsSnapshot& snapshot) const {
    std::uint64_t total_allocs = 0;
    for (std::size_t bucket = 0; bucket < size_bucket_count; ++bucket) {
        const std::uint64_t allocs = size_histogram_[bucket].load(relaxed);
        total_allocs += allocs;
        snapshot.size_histogram[bucket] += allocs;
    }
    snapshot.total_allocs += total_allocs;
    const std::uint64_t total_frees = total_frees_.load(relaxed);
    snapshot.total_frees += total_frees;
    snapshot.live_blocks += total_allocs - total_frees;
}

std::size_t LiveBytes::thread_stripe() {
    if (!has_thread_locals()) {
        return 0;
    }
    static std::atomic<std::size_t> thread_count{0};
    // 0 means not assigned yet.
    thread_local std::size_t stripe_number = 0;
    if (stripe_number == 0) {
        stripe_number = thread_count.fetch_add(1, relaxed) % stripe_count + 1;
    }
    return stripe_number - 1;
}

void LiveBytes::raise_peak(Stripe& stripe, std::int64_t live_bytes) {
    std::int64_t peak_bytes = stripe.peak_bytes.load(relaxed);
    // Retry only while the stored peak is still smaller.
    while (live_bytes > peak_bytes &&
           !stripe.peak_bytes.compare_exchange_weak(peak_bytes, live_bytes, relaxed)) {
    }
}

void LiveBytes::share_pending(Stripe& stripe) {
    const std::int64_t pending_bytes = stripe.pending_bytes.exchange(0, relaxed);
    raise_peak(stripe, shared_bytes_.fetch_add(pending_bytes, relaxed) + pending_bytes);
}

void LiveBytes::on_alloc(std::size_t size) {
    const auto added_bytes = static_cast<std::int64_t>(size);
    Stripe& stripe = stripes_[thread_stripe()];
    // A thread sharing the stripe could count a large pending block twice, so those skip it.
    if (added_bytes >= max_pending_bytes) {
        const std::int64_t shared_bytes =
            shared_bytes_.fetch_add(added_bytes, relaxed) + added_bytes;
        raise_peak(stripe, shared_bytes + stripe.pending_bytes.load(relaxed));
        return;
    }
    const std::int64_t pending_bytes =
        stripe.pending_bytes.fetch_add(added_bytes, relaxed) + added_bytes;
    raise_peak(stripe, shared_bytes_.load(relaxed) + pending_bytes);
    if (pending_bytes >= max_pending_bytes) {
        share_pending(stripe);
    }
}

void LiveBytes::on_free(std::size_t size) {
    const auto removed_bytes = static_cast<std::int64_t>(size);
    if (removed_bytes >= max_pending_bytes) {
        shared_bytes_.fetch_sub(removed_bytes, relaxed);
        return;
    }
    Stripe& stripe = stripes_[thread_stripe()];
    const std::int64_t pending_bytes =
        stripe.pending_bytes.fetch_sub(removed_bytes, relaxed) - removed_bytes;
    if (pending_bytes <= -max_pending_bytes) {
        share_pending(stripe);
    }
}

void LiveBytes::add_to(StatsSnapshot& snapshot) const {
    std::int64_t live_bytes = shared_bytes_.load(relaxed);
    std::int64_t peak_bytes = 0;
    for (const Stripe& stripe : stripes_) {
        live_bytes += stripe.pending_bytes.load(relaxed);
        peak_bytes = std::max(peak_bytes, stripe.peak_bytes.load(relaxed));
    }
    snapshot.live_bytes += static_cast<std::uint64_t>(live_bytes);
    snapshot.peak_bytes += static_cast<std::uint64_t>(std::max(peak_bytes, live_bytes));
}

}  // namespace mlt::core
