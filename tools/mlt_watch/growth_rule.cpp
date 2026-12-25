#include "growth_rule.h"

#include <algorithm>

namespace mlt::watch {

std::optional<Growth> find_growth(const std::vector<Reading>& recent, std::uint64_t earlier_peak,
                                  const GrowthLimits& limits) {
    if (recent.size() != limits.window_size()) {
        return std::nullopt;
    }
    const auto lowest = [&](std::size_t part, std::uint64_t Reading::* member) {
        std::uint64_t value = recent[part * limits.samples].*member;
        for (std::size_t index = 1; index < limits.samples; ++index) {
            value = std::min(value, recent[part * limits.samples + index].*member);
        }
        return value;
    };
    const std::uint64_t oldest = lowest(0, &Reading::bytes);
    const std::uint64_t middle = lowest(1, &Reading::bytes);
    const std::uint64_t newest = lowest(2, &Reading::bytes);
    std::uint64_t peak = earlier_peak;
    for (std::size_t index = 0; index < limits.samples; ++index) {
        peak = std::max(peak, recent[index].bytes);
    }
    if (oldest >= middle || middle >= newest || newest <= peak) {
        return std::nullopt;
    }
    Growth growth;
    growth.bytes = static_cast<std::int64_t>(newest - oldest);
    growth.blocks =
        static_cast<std::int64_t>(lowest(2, &Reading::blocks) - lowest(0, &Reading::blocks));
    growth.start_ms = recent.front().uptime_ms;
    growth.end_ms = recent.back().uptime_ms;
    growth.scans = static_cast<std::uint32_t>(recent.size());
    if (growth.bytes < static_cast<std::int64_t>(limits.min_bytes) &&
        growth.blocks < static_cast<std::int64_t>(limits.min_blocks)) {
        return std::nullopt;
    }
    return growth;
}

void GroupHistory::add(ScanKind kind, const Reading& reading, const GrowthLimits& limits) {
    Series& series = kind == ScanKind::complete ? complete_ : incomplete_;
    if (series.recent.size() == limits.window_size()) {
        series.earlier_peak = std::max(series.earlier_peak, series.recent.front().bytes);
        series.recent.erase(series.recent.begin());
    }
    series.recent.push_back(reading);
    latest_ = reading;
    if (series.recent.size() < limits.window_size()) {
        return;
    }
    if (const auto growth = find_growth(series.recent, series.earlier_peak, limits)) {
        reported_ = *growth;
        state_ = GroupState::growing;
    } else if (state_ == GroupState::growing) {
        state_ = GroupState::stopped;
    }
}

void GrowthTracker::add_scan(const std::vector<GroupReading>& groups, const ShardMask& missing,
                             std::uint64_t uptime_ms) {
    // The start of a program allocates much that it then keeps. A scan that may lack any block can
    // be compared with no other, not even with one of its kind.
    if (++scan_count_ == 1 || missing.all()) {
        return;
    }
    latest_scan_ = scan_count_;
    const ScanKind kind = missing.none() ? ScanKind::complete : ScanKind::incomplete;
    if (kind == ScanKind::incomplete) {
        if (missing != incomplete_mask_) {
            incomplete_mask_ = missing;
            forget_incomplete();
        }
        complete_since_incomplete_ = 0;
    } else if (++complete_since_incomplete_ == limits_.window_size()) {
        // Growth from before these scans is old by now.
        forget_incomplete();
    }
    std::size_t& comparable_count =
        kind == ScanKind::complete ? complete_count_ : incomplete_count_;
    if (++comparable_count >= limits_.window_size()) {
        result_scan_ = scan_count_;
    }

    std::unordered_map<std::uint32_t, Reading> readings;
    for (const GroupReading& group : groups) {
        readings[group.stack_id] = {group.blocks, group.bytes, uptime_ms};
        groups_.emplace(group.stack_id, unseen_);
    }
    const Reading nothing{0, 0, uptime_ms};
    for (auto& [stack_id, history] : groups_) {
        const auto found = readings.find(stack_id);
        history.add(kind, found != readings.end() ? found->second : nothing, limits_);
    }
    unseen_.add(kind, nothing, limits_);
}

void GrowthTracker::forget_incomplete() {
    incomplete_count_ = 0;
    unseen_.forget_incomplete();
    for (auto& [stack_id, history] : groups_) {
        history.forget_incomplete();
    }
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
