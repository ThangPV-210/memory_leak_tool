#include "watch_report.h"

#include <gtest/gtest.h>

using mlt::watch::format_scan;
using mlt::watch::format_summary;
using mlt::watch::GrowthTracker;
using mlt::watch::ShardMask;
using mlt::watch::SourceFrame;

namespace {

constexpr const char* clock_text = "14:05";
constexpr std::uint64_t minute_ms = 60'000;

std::vector<SourceFrame> resolve_two_frames(std::uint32_t stack_id) {
    return {{"memory(12) allocate", "C:\\vc\\memory", 12, true},
            {"x.cpp(9) make", "C:\\app\\x.cpp", 9 + stack_id, false},
            {"app.exe+0x10", "", 0, false}};
}

// Stack 1 grows by 500 blocks of 16 bytes in every scan.
GrowthTracker growing_tracker(std::uint64_t scan_count) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= scan_count; ++scan) {
        tracker.add_scan({{1, scan * 500, scan * 8000}}, {}, scan * minute_ms);
    }
    return tracker;
}

}  // namespace

TEST(WatchReport, NamesAGrowingLeakAndItsUserFrames) {
    EXPECT_EQ(format_scan(growing_tracker(10), {}, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] 1 growing leak\n"
              "C:\\app\\x.cpp(10): warning MLT006: +3,000 blocks, +48,000 bytes over 9 scans (8 "
              "min), now 5,000 blocks, 80,000 bytes\n"
              "    x.cpp(9) make <- app.exe+0x10\n");
}

TEST(WatchReport, SaysWhenItKnowsTooLittle) {
    EXPECT_EQ(format_scan(growing_tracker(9), {}, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] not enough data yet: scan 9 of the 10 needed\n");
    EXPECT_EQ(format_summary(growing_tracker(1), {}, &resolve_two_frames),
              "[mlt watch] summary: not enough data, the program ended after 1 scan of the 10 "
              "needed; use a shorter --interval or let it run longer\n");
}

TEST(WatchReport, SaysThatAScanIsIncompleteEvenWithoutLeaks) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= 10; ++scan) {
        tracker.add_scan({{1, 5, 80}}, {}, scan);
    }
    ShardMask missing;
    missing.set(3);
    EXPECT_EQ(format_scan(tracker, missing, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] no growing leaks (incomplete: 1 of 256 parts of the block list "
              "stayed locked)\n");
    missing.set();
    EXPECT_EQ(format_scan(tracker, missing, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] no growing leaks (incomplete: this scan may lack any block)\n");
}

TEST(WatchReport, SaysWhenIncompleteScansLeaveNothingToCompare) {
    GrowthTracker tracker({});
    ShardMask missing;
    for (std::uint64_t scan = 1; scan <= 12; ++scan) {
        missing.reset().set(scan);
        tracker.add_scan({{1, scan * 500, scan * 8000}}, missing, scan);
    }
    EXPECT_EQ(
        format_scan(tracker, missing, clock_text, &resolve_two_frames),
        "[mlt watch 14:05] not enough data yet: too many scans were incomplete (incomplete: 1 "
        "of 256 parts of the block list stayed locked)\n");
    EXPECT_EQ(format_summary(tracker, {}, &resolve_two_frames),
              "[mlt watch] summary: not enough data, too many of the 12 scans were incomplete\n");
}

TEST(WatchReport, SummarySaysThatTheLastScansGaveNoResult) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= 12; ++scan) {
        tracker.add_scan({{1, 5, 80}}, {}, scan);
    }
    tracker.add_scan({{1, 4, 64}}, ShardMask().set(3), 13);
    EXPECT_EQ(format_summary(tracker, {}, &resolve_two_frames),
              "[mlt watch] summary: no result from the last 1 scan; scan 12 had 0 growing leaks\n");
    tracker.add_scan({{1, 500, 8000}}, ShardMask().set(), 14);
    EXPECT_EQ(
        format_summary(tracker, {}, &resolve_two_frames),
        "[mlt watch] summary: no result from the last 2 scans; scan 12 had 0 growing leaks\n");
}

TEST(WatchReport, NamesTheScanOfOldNumbers) {
    GrowthTracker tracker = growing_tracker(10);
    tracker.add_scan({{1, 5500, 88000}}, ShardMask().set(), 11 * minute_ms);
    EXPECT_EQ(
        format_summary(tracker, {}, &resolve_two_frames),
        "[mlt watch] summary: no result from the last 1 scan; scan 10 had 1 growing leak\n"
        "C:\\app\\x.cpp(10): warning MLT006: still growing: +3,000 blocks, +48,000 bytes over "
        "9 scans (8 min), now 5,000 blocks, 80,000 bytes at scan 10\n"
        "    x.cpp(9) make <- app.exe+0x10\n");
    // This one is read, but there is nothing to compare it with.
    tracker.add_scan({{1, 5900, 94400}}, ShardMask().set(3), 12 * minute_ms);
    EXPECT_NE(format_summary(tracker, {}, &resolve_two_frames)
                  .find("now 5,900 blocks, 94,400 bytes at scan 12\n"),
              std::string::npos);
}

TEST(WatchReport, ShowsAtMostEightFrames) {
    const auto resolve_ten_frames = [](std::uint32_t) {
        return std::vector<SourceFrame>(10, {"f", "", 0, false});
    };
    EXPECT_NE(format_scan(growing_tracker(10), {}, clock_text, resolve_ten_frames)
                  .find("mlt : warning MLT006: "),
              std::string::npos);
    EXPECT_NE(format_scan(growing_tracker(10), {}, clock_text, resolve_ten_frames)
                  .find("\n    f <- f <- f <- f <- f <- f <- f <- f <- ...\n"),
              std::string::npos);
}

TEST(WatchReport, SummaryKeepsLeaksThatStopped) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= 16; ++scan) {
        const std::uint64_t capped = scan < 10 ? scan : 10;
        tracker.add_scan({{1, scan * 10, scan * 100}, {2, capped * 10, capped * 100}}, {},
                         scan * 1000);
    }
    const std::string summary = format_summary(
        tracker, mlt::core::WatchStats{0, 0, 0, 1234, 2048, 4096, {}}, &resolve_two_frames);
    EXPECT_EQ(
        summary,
        "[mlt watch] summary: 1 growing leak in the last of 16 scans, 1 reported earlier that "
        "stopped growing\n"
        "C:\\app\\x.cpp(10): warning MLT006: still growing: +60 blocks, +600 bytes over 9 "
        "scans (8.0 s), now 160 blocks, 1,600 bytes\n"
        "    x.cpp(9) make <- app.exe+0x10\n"
        "C:\\app\\x.cpp(11): note: stopped growing: +40 blocks, +400 bytes over 9 scans (8.0 "
        "s), now 100 blocks, 1,000 bytes\n"
        "    x.cpp(9) make <- app.exe+0x10\n"
        "[mlt watch] last totals: 1,234 live blocks, 2.0 KB, peak 4.0 KB\n");
}
