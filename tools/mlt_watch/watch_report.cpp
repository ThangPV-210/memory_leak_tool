#include "watch_report.h"

#include "core/formatter.h"

namespace mlt::watch {

namespace {

constexpr std::size_t max_shown_groups = 50;
constexpr std::size_t max_shown_frames = 8;

template <class Put>
std::string format_number(Put put) {
    char text[64];
    core::Formatter out(text, sizeof(text));
    put(out);
    return {text, out.length()};
}

std::string thousands(std::uint64_t value) {
    return format_number([value](core::Formatter& out) { out.put_thousands(value); });
}

std::string readable_bytes(std::uint64_t bytes) {
    return format_number([bytes](core::Formatter& out) { out.put_bytes(bytes); });
}

std::string signed_thousands(std::int64_t value) {
    return value < 0 ? '-' + thousands(0 - static_cast<std::uint64_t>(value))
                     : '+' + thousands(static_cast<std::uint64_t>(value));
}

std::string duration(std::uint64_t milliseconds) {
    const std::uint64_t seconds = milliseconds / 1000;
    if (seconds < 10) {
        return std::to_string(seconds) + '.' + std::to_string(milliseconds % 1000 / 100) + " s";
    }
    if (seconds < 120) {
        return std::to_string(seconds) + " s";
    }
    if (seconds < 2 * 60 * 60) {
        return std::to_string(seconds / 60) + " min";
    }
    return std::to_string(seconds / 3600) + " h " + std::to_string(seconds / 60 % 60) + " min";
}

std::string counted(std::size_t count, const char* singular) {
    return thousands(count) + ' ' + singular + (count == 1 ? "" : "s");
}

std::string format_growth(const GrowthTracker& tracker, std::uint32_t stack_id) {
    const GroupHistory& history = tracker.history(stack_id);
    const Growth& growth = history.growth();
    return signed_thousands(growth.blocks) + " blocks, " + signed_thousands(growth.bytes) +
           " bytes over " + counted(growth.scans, "scan") + " (" +
           duration(growth.end_ms - growth.start_ms) + "), now " +
           counted(history.latest().blocks, "block") + ", " +
           counted(history.latest().bytes, "byte") +
           (tracker.scans_since_result() == 0
                ? ""
                : " at scan " + std::to_string(tracker.latest_scan()));
}

// A clickable line, then the call stack without library frames unless nothing else is left.
std::string format_group(const GrowthTracker& tracker, std::uint32_t stack_id,
                         const std::string& kind, const ResolveStack& resolve) {
    const std::vector<SourceFrame> frames = resolve(stack_id);
    std::string location = "mlt ";
    bool has_location = false;
    std::vector<std::string> shown;
    for (const SourceFrame& frame : frames) {
        if (frame.is_library) {
            continue;
        }
        shown.push_back(frame.text);
        if (!has_location && !frame.file.empty()) {
            location = frame.file + '(' + std::to_string(frame.line) + ')';
            has_location = true;
        }
    }
    if (shown.empty()) {
        for (const SourceFrame& frame : frames) {
            shown.push_back(frame.text);
        }
    }
    std::string text = location + ": " + kind + format_growth(tracker, stack_id) + "\n    " +
                       (shown.empty() ? "(unknown stack)" : "");
    for (std::size_t index = 0; index < shown.size() && index < max_shown_frames; ++index) {
        text += (index == 0 ? "" : " <- ") + shown[index];
    }
    return text + (shown.size() > max_shown_frames ? " <- ...\n" : "\n");
}

std::string format_groups(const GrowthTracker& tracker, GroupState state, const std::string& kind,
                          const ResolveStack& resolve) {
    const std::vector<std::uint32_t> stacks = tracker.stacks_in(state);
    std::string text;
    for (std::size_t index = 0; index < stacks.size() && index < max_shown_groups; ++index) {
        text += format_group(tracker, stacks[index], kind, resolve);
    }
    if (stacks.size() > max_shown_groups) {
        text += "... " + thousands(stacks.size() - max_shown_groups) + " more not shown\n";
    }
    return text;
}

}  // namespace

std::string format_scan(const GrowthTracker& tracker, const ShardMask& missing,
                        const std::string& clock, const ResolveStack& resolve) {
    const std::size_t growing_count = tracker.stacks_in(GroupState::growing).size();
    std::string text = "[mlt watch " + clock + "] ";
    if (tracker.scan_count() < tracker.needed_scan_count()) {
        text += "not enough data yet: scan " + std::to_string(tracker.scan_count()) + " of the " +
                std::to_string(tracker.needed_scan_count()) + " needed";
    } else if (!tracker.has_result()) {
        text += "not enough data yet: too many scans were incomplete";
    } else if (growing_count == 0) {
        text += "no growing leaks";
    } else {
        text += counted(growing_count, "growing leak");
    }
    if (missing.all()) {
        text += " (incomplete: this scan may lack any block)";
    } else if (missing.any()) {
        text += " (incomplete: " + std::to_string(missing.count()) + " of " +
                std::to_string(missing.size()) + " parts of the block list stayed locked)";
    }
    return text + '\n' + format_groups(tracker, GroupState::growing, "warning MLT006: ", resolve);
}

std::string format_summary(const GrowthTracker& tracker,
                           const std::optional<core::WatchStats>& last_stats,
                           const ResolveStack& resolve) {
    std::string text = "[mlt watch] summary: ";
    if (tracker.scan_count() < tracker.needed_scan_count()) {
        text += "not enough data, the program ended after " +
                counted(tracker.scan_count(), "scan") + " of the " +
                std::to_string(tracker.needed_scan_count()) +
                " needed; use a shorter --interval or let it run longer\n";
    } else if (!tracker.has_result()) {
        text += "not enough data, too many of the " + counted(tracker.scan_count(), "scan") +
                " were incomplete\n";
    } else {
        const std::size_t growing_count = tracker.stacks_in(GroupState::growing).size();
        const std::size_t ended_count = tracker.stacks_in(GroupState::stopped).size();
        if (tracker.scans_since_result() != 0) {
            text += "no result from the last " + counted(tracker.scans_since_result(), "scan") +
                    "; scan " + std::to_string(tracker.result_scan()) + " had " +
                    counted(growing_count, "growing leak");
        } else {
            text +=
                (growing_count == 0 ? "no growing leaks" : counted(growing_count, "growing leak")) +
                " in the last of " + counted(tracker.scan_count(), "scan");
        }
        if (ended_count != 0) {
            text += ", " + thousands(ended_count) + " reported earlier that stopped growing";
        }
        text += '\n';
    }
    text +=
        format_groups(tracker, GroupState::growing, "warning MLT006: still growing: ", resolve) +
        format_groups(tracker, GroupState::stopped, "note: stopped growing: ", resolve);
    if (last_stats) {
        text += "[mlt watch] last totals: " + thousands(last_stats->live_blocks) +
                " live blocks, " + readable_bytes(last_stats->live_bytes) + ", peak " +
                readable_bytes(last_stats->peak_bytes) + "\n";
    }
    return text;
}

}  // namespace mlt::watch
