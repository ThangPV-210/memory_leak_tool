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
    EXPECT_EQ(format_scan(growing_tracker(5), {}, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] 1 growing leak\n"
              "C:\\app\\x.cpp(10): warning MLT006: +1,500 blocks, +24,000 bytes in 3 min; grew in "
              "3 of 3 scans\n"
              "    x.cpp(9) make <- app.exe+0x10\n");
}

TEST(WatchReport, SaysWhenItKnowsTooLittle) {
    EXPECT_EQ(format_scan(growing_tracker(4), {}, clock_text, &resolve_two_frames),
              "[mlt watch 14:05] not enough data yet: scan 4 of the 5 needed\n");
    EXPECT_EQ(format_summary(growing_tracker(1), {}, &resolve_two_frames),
              "[mlt watch] summary: not enough data, the program ended after 1 scan of the 5 "
              "needed; use a shorter --interval or let it run longer\n");
}

TEST(WatchReport, SaysThatAScanIsIncompleteEvenWithoutLeaks) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= 5; ++scan) {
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

TEST(WatchReport, ShowsAtMostEightFrames) {
    const auto resolve_ten_frames = [](std::uint32_t) {
        return std::vector<SourceFrame>(10, {"f", "", 0, false});
    };
    EXPECT_NE(format_scan(growing_tracker(5), {}, clock_text, resolve_ten_frames)
                  .find("mlt : warning MLT006: "),
              std::string::npos);
    EXPECT_NE(format_scan(growing_tracker(5), {}, clock_text, resolve_ten_frames)
                  .find("\n    f <- f <- f <- f <- f <- f <- f <- f <- ...\n"),
              std::string::npos);
}

TEST(WatchReport, SummaryKeepsLeaksThatEnded) {
    GrowthTracker tracker({});
    for (std::uint64_t scan = 1; scan <= 9; ++scan) {
        const std::uint64_t capped = scan < 5 ? scan : 5;
        tracker.add_scan({{1, scan * 10, scan * 100},
                          {2, capped * 10, capped * 100},
                          {3, scan < 6 ? scan * 10 : 1, scan < 6 ? scan * 100 : 1}},
                         {}, scan * 1000);
    }
    const std::string summary = format_summary(
        tracker, mlt::core::WatchStats{0, 0, 0, 1234, 2048, 4096, {}}, &resolve_two_frames);
    EXPECT_EQ(summary,
              "[mlt watch] summary: 1 growing leak in the last of 9 scans, 2 reported earlier that "
              "stopped growing\n"
              "C:\\app\\x.cpp(10): warning MLT006: still growing: +70 blocks, +700 bytes in 7.0 s; "
              "grew in 7 of 7 scans\n"
              "    x.cpp(9) make <- app.exe+0x10\n"
              "C:\\app\\x.cpp(11): note: stopped growing: +30 blocks, +300 bytes in 5.0 s; grew in "
              "3 of 5 scans\n"
              "    x.cpp(9) make <- app.exe+0x10\n"
              "C:\\app\\x.cpp(12): note: shrank again: +30 blocks, +300 bytes in 3.0 s; grew in 3 "
              "of 3 scans\n"
              "    x.cpp(9) make <- app.exe+0x10\n"
              "[mlt watch] last totals: 1,234 live blocks, 2.0 KB, peak 4.0 KB\n");
}
