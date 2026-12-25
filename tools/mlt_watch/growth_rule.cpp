#include "growth_rule.h"

#include <algorithm>

namespace mlt::watch {

namespace {

// True when every shard missing in part is missing in whole too.
bool is_subset(const ShardMask& part, const ShardMask& whole) { return (part & ~whole).none(); }

}  // namespace

void GroupHistory::add(const Reading& reading, const GrowthLimits& limits) {
    if (!has_mark_) {
        has_mark_ = true;
        mark_ = reading;
        return;
    }
    ++current_.scans;
    const bool reads_no_more = is_subset(mark_.missing, reading.missing);
    const bool reads_no_less = is_subset(reading.missing, mark_.missing);
    if (reading.blocks > mark_.blocks && reads_no_more) {
        on_growth(reading, limits);
    } else if (reading.blocks < mark_.blocks && reads_no_less) {
        on_shrink();
        mark_ = reading;
    } else if (reading.blocks == mark_.blocks && reading.missing == mark_.missing) {
        on_steady(limits);
    } else if (!reads_no_more) {
        // Settles nothing, but it counts shards that the mark lacks.
        mark_ = reading;
    }
    if (state_ == GroupState::growing) {
        current_.end_ms = reading.uptime_ms;
        reported_ = current_;
    }
}

void GroupHistory::on_growth(const Reading& reading, const GrowthLimits& limits) {
    if (growing_streak_ == 0 && state_ != GroupState::growing) {
        current_ = {};
        current_.start_ms = mark_.uptime_ms;
        current_.scans = 1;
    }
    ++growing_streak_;
    steady_streak_ = 0;
    ++current_.grown_scans;
    current_.blocks += reading.blocks - mark_.blocks;
    current_.bytes += static_cast<std::int64_t>(reading.bytes - mark_.bytes);
    mark_ = reading;
    const bool is_large = current_.blocks >= limits.min_blocks ||
                          current_.bytes >= static_cast<std::int64_t>(limits.min_bytes);
    if (growing_streak_ >= limits.samples && is_large) {
        state_ = GroupState::growing;
    }
}

void GroupHistory::on_steady(const GrowthLimits& limits) {
    growing_streak_ = 0;
    ++steady_streak_;
    if (state_ == GroupState::growing && steady_streak_ >= limits.samples) {
        state_ = GroupState::steady;
    }
}

void GroupHistory::on_shrink() {
    growing_streak_ = 0;
    steady_streak_ = 0;
    if (state_ == GroupState::growing) {
        state_ = GroupState::shrunk;
    }
}

void GrowthTracker::add_scan(const std::vector<GroupReading>& groups, const ShardMask& missing,
                             std::uint64_t uptime_ms) {
    // The start of a program allocates much that it then keeps.
    if (++scan_count_ == 1) {
        return;
    }
    std::unordered_map<std::uint32_t, Reading> readings;
    for (const GroupReading& group : groups) {
        readings[group.stack_id] = {group.blocks, group.bytes, missing, uptime_ms};
        groups_.emplace(group.stack_id, unseen_);
    }
    const Reading nothing{0, 0, missing, uptime_ms};
    for (auto& [stack_id, history] : groups_) {
        const auto found = readings.find(stack_id);
        history.add(found != readings.end() ? found->second : nothing, limits_);
    }
    unseen_.add(nothing, limits_);
}

std::vector<std::uint32_t> GrowthTracker::stacks_in(GroupState state) const {
    std::vector<std::uint32_t> found;
    for (const auto& [stack_id, history] : groups_) {
        if (history.state() == state) {
            found.push_back(stack_id);
        }
    }
    std::sort(found.begin(), found.end(), [this](std::uint32_t left, std::uint32_t right) {
        const std::int64_t left_bytes = history(left).growth().bytes;
        const std::int64_t right_bytes = history(right).growth().bytes;
        return left_bytes != right_bytes ? left_bytes > right_bytes : left < right;
    });
    return found;
}

}  // namespace mlt::watch
