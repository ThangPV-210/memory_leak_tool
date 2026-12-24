#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "core/hash.h"
#include "runtime/registry.h"

namespace {

using Clock = std::chrono::steady_clock;

constexpr std::size_t block_counts[] = {100'000, 1'000'000};
constexpr std::size_t round_count = 101;
// Matches registry.cpp.
constexpr unsigned shard_bits = 8;

double microseconds_between(Clock::time_point begin, Clock::time_point end) {
    return std::chrono::duration<double, std::micro>(end - begin).count();
}

// A shard lasts from its first block to the first block of the next one, so the clock is read
// once per shard and does not slow the blocks down.
struct ShardTimes {
    std::uint64_t shard = ~std::uint64_t{0};
    std::size_t shard_blocks = 0;
    std::size_t total_blocks = 0;
    std::size_t total_bytes = 0;
    Clock::time_point shard_begin;
    std::vector<double> hold_times;

    void finish_shard(Clock::time_point now) {
        if (shard_blocks != 0) {
            hold_times.push_back(microseconds_between(shard_begin, now));
        }
        total_blocks += shard_blocks;
        shard_blocks = 0;
        shard_begin = now;
    }
};

void visit_block(const void* ptr, const mlt::core::AllocRecord& record, void* context) {
    auto& times = *static_cast<ShardTimes*>(context);
    const std::uint64_t shard =
        mlt::core::mix64(reinterpret_cast<std::uintptr_t>(ptr)) >> (64 - shard_bits);
    if (shard != times.shard) {
        times.finish_shard(Clock::now());
        times.shard = shard;
    }
    ++times.shard_blocks;
    times.total_bytes += record.size;
}

double median_of(std::vector<double> values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

bool print_case(std::size_t block_count) {
    // A new registry each time, because its tables never shrink.
    if (!mlt::runtime::init_registry()) {
        std::fprintf(stderr, "cannot create the registry\n");
        return false;
    }
    for (std::size_t index = 1; index <= block_count; ++index) {
        // The registry only stores addresses, so the blocks need no memory.
        const auto* const block = reinterpret_cast<const void*>(index * 16);
        if (!mlt::runtime::track_block(block, 16, 0)) {
            std::fprintf(stderr, "cannot track block %zu\n", index);
            return false;
        }
    }
    const std::atomic<bool> stop_requested{false};
    std::vector<double> scan_times;
    std::vector<double> longest_holds;
    double hold_sum = 0;
    std::size_t hold_count = 0;
    for (std::size_t round = 0; round < round_count; ++round) {
        ShardTimes times;
        times.hold_times.reserve(std::size_t{1} << shard_bits);
        const Clock::time_point begin = Clock::now();
        const mlt::runtime::ScanResult result =
            mlt::runtime::scan_blocks(&visit_block, &times, stop_requested);
        const Clock::time_point end = Clock::now();
        times.finish_shard(end);
        if (!result.is_complete() || times.total_blocks != block_count ||
            times.total_bytes != block_count * 16) {
            std::fprintf(stderr, "the scan missed blocks\n");
            return false;
        }
        scan_times.push_back(microseconds_between(begin, end));
        longest_holds.push_back(
            *std::max_element(times.hold_times.begin(), times.hold_times.end()));
        for (const double hold_time : times.hold_times) {
            hold_sum += hold_time;
        }
        hold_count += times.hold_times.size();
    }
    std::printf("| %zu | %.2f | %.2f | %.1f | %.1f | %.1f |\n", block_count,
                median_of(scan_times) / 1000,
                *std::max_element(scan_times.begin(), scan_times.end()) / 1000,
                hold_sum / static_cast<double>(hold_count), median_of(longest_holds),
                *std::max_element(longest_holds.begin(), longest_holds.end()));
    return true;
}

}  // namespace

int main() {
    std::printf("%zu scans per row\n\n", round_count);
    std::printf(
        "| Blocks | Scan, median (ms) | Scan, longest (ms) | Shard, mean (us) | "
        "Shard, longest of a median scan (us) | Shard, longest (us) |\n");
    std::printf("|---:|---:|---:|---:|---:|---:|\n");
    for (const std::size_t block_count : block_counts) {
        if (!print_case(block_count)) {
            return 1;
        }
    }
    return 0;
}
