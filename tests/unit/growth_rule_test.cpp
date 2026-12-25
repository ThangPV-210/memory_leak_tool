#include "growth_rule.h"

#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

using mlt::watch::find_growth;
using mlt::watch::GroupHistory;
using mlt::watch::GroupState;
using mlt::watch::GrowthLimits;
using mlt::watch::GrowthTracker;
using mlt::watch::Reading;
using mlt::watch::ScanKind;
using mlt::watch::ShardMask;

namespace {

constexpr std::uint64_t kilobyte = 1024;
constexpr std::uint64_t scan_ms = 1000;

std::string flags_of(const std::vector<Reading>& readings, const GrowthLimits& limits = {}) {
    GroupHistory history;
    std::string flags;
    for (const Reading& reading : readings) {
        history.add(ScanKind::complete, reading, limits);
        flags += history.state() == GroupState::growing ? '#' : '.';
    }
    return flags;
}

// One character per scan, # while the stack is reported. Blocks of 1 KB.
std::string flags_of(const std::vector<std::uint64_t>& block_counts,
                     const GrowthLimits& limits = {}) {
    std::vector<Reading> readings;
    for (const std::uint64_t blocks : block_counts) {
        readings.push_back({blocks, blocks * kilobyte, 0});
    }
    return flags_of(readings, limits);
}

std::string flags_of_one_block(const std::vector<std::uint64_t>& sizes) {
    std::vector<Reading> readings;
    for (const std::uint64_t size : sizes) {
        readings.push_back({1, size, 0});
    }
    return flags_of(readings);
}

ShardMask mask_of(const std::vector<std::size_t>& shards) {
    ShardMask mask;
    for (const std::size_t shard : shards) {
        mask.set(shard);
    }
    return mask;
}

// Feeds scans of one stack with blocks of 1 KB; the first scan, which does not count, is done.
class Scans {
public:
    explicit Scans(GrowthLimits limits = {}) : tracker(limits) { tracker.add_scan({}, {}, 0); }

    void add(std::uint64_t blocks, const ShardMask& missing = {}) {
        uptime_ms_ += scan_ms;
        tracker.add_scan({{stack_id, blocks, blocks * kilobyte}}, missing, uptime_ms_);
    }
    GroupState state() const { return tracker.history(stack_id).state(); }

    static constexpr std::uint32_t stack_id = 7;
    GrowthTracker tracker;

private:
    std::uint64_t uptime_ms_ = 0;
};

}  // namespace

// The sequences come from the simulation that the rule was chosen with, and so do the flags.
TEST(GrowthRule, ARandomCountIsNoLeak) {
    EXPECT_EQ(
        flags_of({2, 9,  2, 9, 12, 16, 8,  12, 8,  0,  14, 15, 17, 2,  7,  8,  9,  14, 13, 15,
                  0, 3,  8, 8, 15, 16, 0,  7,  18, 17, 14, 16, 18, 9,  15, 9,  18, 9,  19, 1,
                  2, 16, 0, 2, 9,  0,  17, 5,  6,  14, 16, 14, 10, 11, 10, 14, 9,  2,  9,  11}),
        "............................................................");
}

TEST(GrowthRule, ALoadThatComesAndGoesIsReportedForAShortTimeOnly) {
    EXPECT_EQ(
        flags_of({77, 70, 60, 50, 41, 37, 27, 23, 23, 25, 29, 36, 46, 54, 60, 70, 79, 82, 80, 84,
                  76, 72, 63, 51, 46, 37, 26, 26, 24, 26, 28, 37, 41, 54, 61, 69, 75, 82, 82, 80,
                  74, 73, 60, 52, 44, 36, 26, 22, 20, 23, 28, 34, 45, 52, 60, 72, 75, 80, 85, 79}),
        "..................##........................................");
}

TEST(GrowthRule, ACountThatWandersIsReportedForAShortTimeOnly) {
    EXPECT_EQ(
        flags_of({20, 22, 22, 18, 22, 24, 27, 28, 31, 28, 29, 28, 28, 30, 26, 23, 19, 21, 23, 27,
                  26, 26, 30, 30, 29, 29, 29, 25, 26, 26, 24, 25, 25, 25, 25, 27, 26, 22, 19, 16,
                  17, 21, 17, 16, 16, 12, 16, 18, 17, 16, 14, 14, 16, 12, 8,  11, 14, 16, 15, 17}),
        ".........###................................................");
}

TEST(GrowthRule, SuddenPeaksAreNoLeak) {
    EXPECT_EQ(flags_of({0, 3, 0, 3, 2,  0,  0, 3,  1, 1, 35, 0,  3, 30, 0, 0, 1, 3, 1, 26,
                        1, 2, 0, 0, 24, 1,  3, 1,  3, 3, 2,  1,  2, 1,  0, 0, 3, 2, 3, 1,
                        2, 1, 1, 2, 1,  22, 1, 59, 0, 1, 3,  43, 1, 0,  1, 2, 3, 2, 3, 1}),
              "............................................................");
}

TEST(GrowthRule, ABlockThatIsKeptIsNoLeak) {
    EXPECT_EQ(flags_of({0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
                        0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
                        0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   100, 100, 100, 100,
                        100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100}),
              "............................................................");
}

TEST(GrowthRule, ASteadyLeakIsReportedFromTheNinthReadingOn) {
    EXPECT_EQ(
        flags_of({0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11, 12, 13, 14, 15, 16, 17, 18, 19,
                  20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39,
                  40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59}),
        "........####################################################");
}

TEST(GrowthRule, ALeakBelowANoisyLoadIsStillReportedAtTheEnd) {
    EXPECT_EQ(flags_of({34,  31,  37,  37,  53,  60,  96,  94,  113, 127, 102, 136, 146, 166, 175,
                        190, 160, 209, 206, 206, 212, 220, 246, 239, 242, 252, 292, 308, 308, 314,
                        333, 320, 348, 350, 372, 354, 385, 380, 403, 416, 438, 420, 450, 444, 466,
                        487, 490, 494, 489, 499, 539, 516, 547, 548, 553, 558, 583, 587, 597, 600}),
              "........##########.##.######################################");
}

TEST(GrowthRule, ASlowLeakIsReported) {
    EXPECT_EQ(
        flags_of({0,  0,  0,  1,  1,  1,  2,  2,  2,  3,  3,  3,  4,  4,  4,  5,  5,  5,  6,  6,
                  6,  7,  7,  7,  8,  8,  8,  9,  9,  9,  10, 10, 10, 11, 11, 11, 12, 12, 12, 13,
                  13, 13, 14, 14, 14, 15, 15, 15, 16, 16, 16, 17, 17, 17, 18, 18, 18, 19, 19, 19}),
        "........####################################################");
}

TEST(GrowthRule, AVectorThatGrowsByHalfIsReportedOnTheWayOnly) {
    EXPECT_EQ(flags_of_one_block(
                  {4000,   9000,   13500,  20248,  20248,  30372,  30372,  45556,  45556,  45556,
                   45556,  68332,  68332,  68332,  68332,  68332,  68332,  102496, 102496, 102496,
                   102496, 102496, 102496, 102496, 102496, 153744, 153744, 153744, 153744, 153744,
                   153744, 153744, 153744, 153744, 153744, 153744, 153744, 153744, 230616, 230616,
                   230616, 230616, 230616, 230616, 230616, 230616, 230616, 230616, 230616, 230616,
                   230616, 230616, 230616, 230616, 230616, 230616, 230616, 345924, 345924, 345924}),
              "........####.##.............................................");
}

TEST(GrowthRule, ComparesTheLowestReadingsOfThreeParts) {
    EXPECT_EQ(flags_of({5, 1, 9, 9, 2, 9, 10, 11, 12}), "........#");
    // No rise from the oldest to the middle part, or from the middle to the newest.
    EXPECT_EQ(flags_of({5, 2, 9, 9, 2, 9, 10, 11, 12}), ".........");
    EXPECT_EQ(flags_of({5, 1, 6, 10, 11, 12, 10, 13, 14}), ".........");
}

TEST(GrowthRule, AnEarlierPeakHidesALeakUntilTheLeakIsHigher) {
    // The peak is in the oldest part, then before it.
    EXPECT_EQ(flags_of({1, 20, 1, 5, 6, 7, 20, 21, 22}), ".........");
    EXPECT_EQ(flags_of({1, 19, 1, 5, 6, 7, 20, 21, 22}), "........#");
    EXPECT_EQ(flags_of({14, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18}),
              "..................##");
}

TEST(GrowthRule, NeedsTenBlocksOrOneKilobyte) {
    const auto readings = [](std::uint64_t block_step, std::uint64_t byte_step) {
        std::vector<Reading> steps;
        for (std::uint64_t part = 0; part < 3; ++part) {
            steps.insert(steps.end(), 3, {part * block_step, part * byte_step, 0});
        }
        return steps;
    };
    EXPECT_FALSE(find_growth(readings(4, 511), 0, {}));
    EXPECT_TRUE(find_growth(readings(5, 1), 0, {}));
    EXPECT_TRUE(find_growth(readings(0, 512), 0, {}));
}

TEST(GrowthRule, FewerBlocksCanStillGrowInBytes) {
    std::vector<Reading> readings;
    for (std::uint64_t scan = 0; scan < 9; ++scan) {
        readings.push_back({20 - scan, scan * kilobyte, scan * scan_ms});
    }
    const auto growth = find_growth(readings, 0, {});
    ASSERT_TRUE(growth);
    EXPECT_EQ(growth->blocks, -6);
    EXPECT_EQ(growth->bytes, 6 * static_cast<std::int64_t>(kilobyte));
    EXPECT_EQ(growth->scans, 9u);
    EXPECT_EQ(growth->end_ms - growth->start_ms, 8 * scan_ms);
}

TEST(GrowthRule, SamplesSetsTheSizeOfTheParts) {
    EXPECT_EQ(flags_of({0, 1, 2, 3}, {1, 1, 1}), "..##");
    EXPECT_EQ(flags_of({0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}, {4, 1, 1}), "...........##");
}

TEST(GrowthRule, IsReportedAgainAfterItStopped) {
    std::vector<std::uint64_t> blocks = {0, 1, 2, 3, 4, 5, 6, 7, 8, 8, 8, 8, 8, 8, 8};
    EXPECT_EQ(flags_of(blocks), "........#####..");
    blocks.insert(blocks.end(), {9, 10, 11, 12, 13, 14});
    EXPECT_EQ(flags_of(blocks), "........#####.......#");
}

TEST(GrowthTracker, LeavesTheFirstScanOut) {
    GrowthTracker tracker({});
    EXPECT_EQ(tracker.needed_scan_count(), 10u);
    for (std::uint64_t scan = 1; scan <= 9; ++scan) {
        tracker.add_scan({{7, scan, scan * kilobyte}}, {}, scan * scan_ms);
    }
    EXPECT_FALSE(tracker.has_result());
    EXPECT_EQ(tracker.history(7).state(), GroupState::never_reported);
    tracker.add_scan({{7, 10, 10 * kilobyte}}, {}, 10 * scan_ms);
    EXPECT_TRUE(tracker.has_result());
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{7}));

    // A peak in the first scan hides nothing either.
    GrowthTracker with_peak({});
    with_peak.add_scan({{7, 99, 99 * kilobyte}}, {}, 1);
    for (std::uint64_t scan = 2; scan <= 10; ++scan) {
        with_peak.add_scan({{7, scan, scan * kilobyte}}, {}, scan * scan_ms);
    }
    EXPECT_EQ(with_peak.history(7).state(), GroupState::growing);
}

TEST(GrowthTracker, ANewStackGrowsFromNothingAndAGoneOneStops) {
    GrowthTracker tracker({1, 1, 1});
    tracker.add_scan({}, {}, 1);
    tracker.add_scan({}, {}, 2);
    tracker.add_scan({{1, 10, 100}, {2, 10, 200}}, {}, 3);
    tracker.add_scan({{1, 20, 200}, {2, 20, 400}}, {}, 4);
    // The larger growth in bytes comes first.
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{2, 1}));
    EXPECT_EQ(tracker.history(1).growth().blocks, 20);
    tracker.add_scan({{2, 30, 600}}, {}, 5);
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{2}));
    EXPECT_EQ(tracker.stacks_in(GroupState::stopped), (std::vector<std::uint32_t>{1}));
    EXPECT_EQ(tracker.history(1).growth().blocks, 20);
    EXPECT_EQ(tracker.history(1).latest().blocks, 0u);
}

TEST(GrowthTracker, ANewStackCountsAsNothingInBothSeries) {
    Scans scans({1, 1, 1});
    const ShardMask missing = mask_of({5});
    scans.tracker.add_scan({}, missing, 1);
    scans.tracker.add_scan({}, {}, 2);
    scans.add(1, missing);
    EXPECT_EQ(scans.state(), GroupState::never_reported);
    scans.add(2, missing);
    EXPECT_EQ(scans.state(), GroupState::growing);
}

TEST(GrowthTracker, AMissingShardFoundAgainIsNoGrowth) {
    // The 110 lacks a shard, so 150 may only have found its blocks again.
    Scans scans({1, 10, 1024});
    scans.add(100);
    scans.add(110, mask_of({5}));
    scans.add(150);
    scans.add(150);
    EXPECT_EQ(scans.state(), GroupState::never_reported);
}

TEST(GrowthTracker, IncompleteScansInBetweenDoNotHideALeak) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 17; ++blocks) {
        EXPECT_TRUE(scans.tracker.stacks_in(GroupState::growing).empty());
        // Every other scan skips a shard, each time another one.
        scans.add(blocks, blocks % 2 == 0 ? ShardMask() : mask_of({blocks}));
    }
    EXPECT_EQ(scans.state(), GroupState::growing);
    // Nine complete readings, two seconds apart.
    EXPECT_EQ(scans.tracker.history(Scans::stack_id).growth().scans, 9u);
    EXPECT_EQ(scans.tracker.history(Scans::stack_id).growth().end_ms -
                  scans.tracker.history(Scans::stack_id).growth().start_ms,
              16 * scan_ms);
    // Fewer blocks without a shard settle nothing.
    scans.add(1, mask_of({9}));
    EXPECT_EQ(scans.state(), GroupState::growing);
}

TEST(GrowthTracker, AShardThatStaysLockedDoesNotHideALeak) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 9; ++blocks) {
        EXPECT_FALSE(scans.tracker.has_result());
        scans.add(blocks, mask_of({5}));
    }
    EXPECT_EQ(scans.state(), GroupState::growing);
    EXPECT_TRUE(scans.tracker.has_result());
}

TEST(GrowthTracker, EachSeriesHasItsOwnPeak) {
    Scans scans;
    scans.add(500, mask_of({5}));
    for (std::uint64_t blocks = 0; blocks < 9; ++blocks) {
        scans.add(blocks);
    }
    EXPECT_EQ(scans.state(), GroupState::growing);
}

TEST(GrowthTracker, OtherMissingShardsStartTheirSeriesAgain) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 30; ++blocks) {
        scans.add(blocks, mask_of({blocks < 8 ? std::size_t{1} : blocks % 2 + 2}));
    }
    EXPECT_EQ(scans.state(), GroupState::never_reported);
    EXPECT_FALSE(scans.tracker.has_result());
    EXPECT_GT(scans.tracker.scan_count(), scans.tracker.needed_scan_count());
}

TEST(GrowthTracker, OldIncompleteScansAreForgotten) {
    Scans scans;
    const ShardMask missing = mask_of({5});
    for (std::uint64_t blocks = 1; blocks <= 8; ++blocks) {
        scans.add(blocks * 100, missing);
    }
    for (int scan = 0; scan < 191; ++scan) {
        scans.add(900);
    }
    scans.add(900, missing);
    EXPECT_EQ(scans.state(), GroupState::never_reported);
    EXPECT_EQ(scans.tracker.scans_since_result(), 1u);
}

TEST(GrowthTracker, IncompleteScansAreKeptUntilNineCompleteOnesFollow) {
    const ShardMask missing = mask_of({5});
    for (const int complete_count : {8, 9}) {
        Scans scans;
        for (std::uint64_t blocks = 1; blocks <= 8; ++blocks) {
            scans.add(blocks * 100, missing);
        }
        for (int scan = 0; scan < complete_count; ++scan) {
            scans.add(900);
        }
        scans.add(900, missing);
        EXPECT_EQ(scans.state(),
                  complete_count == 8 ? GroupState::growing : GroupState::never_reported);
    }
}

TEST(GrowthTracker, CompleteScansInBetweenDoNotDropTheIncompleteOnes) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 9; ++blocks) {
        scans.add(900);
        scans.add(blocks * 100, mask_of({5}));
    }
    EXPECT_EQ(scans.state(), GroupState::growing);
}

TEST(GrowthTracker, CountsTheScansSinceTheLastResult) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 9; ++blocks) {
        EXPECT_EQ(scans.tracker.result_scan(), 0u);
        scans.add(5);
    }
    EXPECT_EQ(scans.tracker.result_scan(), 10u);
    EXPECT_EQ(scans.tracker.scans_since_result(), 0u);
    // One scan that may lack any block, then scans that each skip another shard.
    scans.add(5, ShardMask().set());
    EXPECT_EQ(scans.tracker.latest_scan(), 10u);
    for (std::size_t shard = 0; shard < 7; ++shard) {
        scans.add(5, mask_of({shard}));
    }
    EXPECT_EQ(scans.tracker.latest_scan(), 18u);
    EXPECT_EQ(scans.tracker.scans_since_result(), 8u);
    EXPECT_FALSE(scans.tracker.has_lost_track());
    scans.add(5, mask_of({7}));
    EXPECT_EQ(scans.tracker.scans_since_result(), 9u);
    EXPECT_TRUE(scans.tracker.has_lost_track());
    EXPECT_EQ(scans.tracker.result_scan(), 10u);
    scans.add(5);
    EXPECT_EQ(scans.tracker.scans_since_result(), 0u);
    EXPECT_FALSE(scans.tracker.has_lost_track());
}

TEST(GrowthTracker, AScanThatMayLackAnyBlockIsComparedWithNone) {
    Scans scans;
    for (std::uint64_t blocks = 0; blocks < 12; ++blocks) {
        scans.add(blocks, ShardMask().set());
    }
    EXPECT_FALSE(scans.tracker.has_result());
    EXPECT_FALSE(scans.tracker.has_lost_track());
    EXPECT_TRUE(scans.tracker.stacks_in(GroupState::growing).empty());
}
