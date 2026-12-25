#pragma once

#include <bitset>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

#include "core/watch_protocol.h"

namespace mlt::watch {

using ShardMask = std::bitset<core::watch_shard_count>;

struct GrowthLimits {
    // The rule compares three parts of this many scans each.
    std::uint32_t samples = 3;
    // Either growth is enough.
    std::uint64_t min_blocks = 10;
    std::uint64_t min_bytes = 1024;

    std::size_t window_size() const { return std::size_t{3} * samples; }
};

// What one scan counted of one stack.
struct Reading {
    std::uint64_t blocks = 0;
    std::uint64_t bytes = 0;
    std::uint64_t uptime_ms = 0;
};

// From the lowest reading of the oldest part to the lowest of the newest part.
struct Growth {
    std::int64_t blocks = 0;
    std::int64_t bytes = 0;
    std::uint64_t start_ms = 0;
    std::uint64_t end_ms = 0;
    std::uint32_t scans = 0;
};

// The rule: the lowest bytes rise from part to part, and the newest part stays above every reading
// before the middle part. recent holds window_size() readings, oldest first; earlier_peak is the
// highest bytes before them.
std::optional<Growth> find_growth(const std::vector<Reading>& recent, std::uint64_t earlier_peak,
                                  const GrowthLimits& limits);

enum class GroupState { never_reported, growing, stopped };

// Counts without the same shards cannot be compared, so complete and incomplete scans are apart.
enum class ScanKind { complete, incomplete };

// Follows one stack from scan to scan.
class GroupHistory {
public:
    void add(ScanKind kind, const Reading& reading, const GrowthLimits& limits);
    void forget_incomplete() { incomplete_ = {}; }

    GroupState state() const { return state_; }
    // Of the last time it was reported.
    const Growth& growth() const { return reported_; }
    // Of the last scan that was added.
    const Reading& latest() const { return latest_; }

private:
    struct Series {
        std::vector<Reading> recent;
        std::uint64_t earlier_peak = 0;
    };

    Series complete_;
    Series incomplete_;
    Reading latest_;
    Growth reported_;
    GroupState state_ = GroupState::never_reported;
};

struct GroupReading {
    std::uint32_t stack_id;
    std::uint64_t blocks;
    std::uint64_t bytes;
};

// Applies the rule to every stack of the program.
class GrowthTracker {
public:
    explicit GrowthTracker(const GrowthLimits& limits) : limits_(limits) {}

    void add_scan(const std::vector<GroupReading>& groups, const ShardMask& missing,
                  std::uint64_t uptime_ms);

    std::uint32_t scan_count() const { return scan_count_; }
    // The first scan is left out.
    std::size_t needed_scan_count() const { return limits_.window_size() + 1; }
    // Incomplete scans can make it take longer than needed_scan_count.
    bool has_result() const { return result_scan_ != 0; }
    // The last scan that settled the state of the stacks, 0 before the first.
    std::uint32_t result_scan() const { return result_scan_; }
    std::uint32_t scans_since_result() const { return scan_count_ - result_scan_; }
    // The scans since the last result are as many as the rule needs for a new one.
    bool has_lost_track() const {
        return has_result() && scans_since_result() >= limits_.window_size();
    }
    // The scan that the latest readings come from.
    std::uint32_t latest_scan() const { return latest_scan_; }

    // The stacks in this state, the one that grew by the most bytes first.
    std::vector<std::uint32_t> stacks_in(GroupState state) const;
    const GroupHistory& history(std::uint32_t stack_id) const { return groups_.at(stack_id); }

private:
    void forget_incomplete();

    GrowthLimits limits_;
    std::uint32_t scan_count_ = 0;
    std::size_t complete_count_ = 0;
    std::size_t incomplete_count_ = 0;
    // Of the last incomplete scan.
    ShardMask incomplete_mask_;
    std::size_t complete_since_incomplete_ = 0;
    std::uint32_t result_scan_ = 0;
    std::uint32_t latest_scan_ = 0;
    std::unordered_map<std::uint32_t, GroupHistory> groups_;
    // A stack no scan has found so far; a new one starts as a copy.
    GroupHistory unseen_;
};

}  // namespace mlt::watch
