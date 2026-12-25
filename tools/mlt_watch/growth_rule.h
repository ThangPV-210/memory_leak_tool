#pragma once

#include <bitset>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/watch_protocol.h"

namespace mlt::watch {

using ShardMask = std::bitset<core::watch_shard_count>;

struct GrowthLimits {
    // Growing scans in a row that make a leak, and steady ones that end it.
    std::uint32_t samples = 3;
    // Either total is enough.
    std::uint64_t min_blocks = 10;
    std::uint64_t min_bytes = 1024;
};

// What one scan found of one stack. Blocks in the missing shards were not counted.
struct Reading {
    std::uint64_t blocks = 0;
    std::uint64_t bytes = 0;
    ShardMask missing;
    std::uint64_t uptime_ms = 0;
};

// Counted from the reading before the first growth.
struct Growth {
    std::uint64_t blocks = 0;
    std::int64_t bytes = 0;
    std::uint64_t start_ms = 0;
    std::uint64_t end_ms = 0;
    std::uint32_t grown_scans = 0;
    std::uint32_t scans = 0;
};

enum class GroupState { never_reported, growing, steady, shrunk };

// Follows one stack from scan to scan. A count without some shards is only a lower limit, so each
// reading is compared with a mark, the last reading that settled something.
class GroupHistory {
public:
    void add(const Reading& reading, const GrowthLimits& limits);

    GroupState state() const { return state_; }
    // Of the last time it was reported.
    const Growth& growth() const { return reported_; }

private:
    void on_growth(const Reading& reading, const GrowthLimits& limits);
    void on_steady(const GrowthLimits& limits);
    void on_shrink();

    bool has_mark_ = false;
    Reading mark_;
    std::uint32_t growing_streak_ = 0;
    std::uint32_t steady_streak_ = 0;
    Growth current_;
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
    // The first scan is left out, the second one only gives the first marks.
    std::uint32_t needed_scan_count() const { return limits_.samples + 2; }
    bool has_enough_scans() const { return scan_count_ >= needed_scan_count(); }

    // The stacks in this state, the one that grew by the most bytes first.
    std::vector<std::uint32_t> stacks_in(GroupState state) const;
    const GroupHistory& history(std::uint32_t stack_id) const { return groups_.at(stack_id); }

private:
    GrowthLimits limits_;
    std::uint32_t scan_count_ = 0;
    std::unordered_map<std::uint32_t, GroupHistory> groups_;
    // A stack no scan has found so far; a new one starts as a copy.
    GroupHistory unseen_;
};

}  // namespace mlt::watch
