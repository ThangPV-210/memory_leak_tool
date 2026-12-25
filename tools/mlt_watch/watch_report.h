#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "core/watch_protocol.h"
#include "growth_rule.h"
#include "symbolizer.h"

namespace mlt::watch {

using ResolveStack = std::function<std::vector<SourceFrame>(std::uint32_t stack_id)>;

// The lines for one scan. clock is the local time as HH:MM.
std::string format_scan(const GrowthTracker& tracker, const ShardMask& missing,
                        const std::string& clock, const ResolveStack& resolve);

// The lines after the program has ended, with every stack that was ever reported.
std::string format_summary(const GrowthTracker& tracker,
                           const std::optional<core::WatchStats>& last_stats,
                           const ResolveStack& resolve);

}  // namespace mlt::watch
