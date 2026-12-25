#include "growth_rule.h"

#include <gtest/gtest.h>

#include <initializer_list>
#include <vector>

using mlt::watch::GroupHistory;
using mlt::watch::GroupState;
using mlt::watch::Growth;
using mlt::watch::GrowthLimits;
using mlt::watch::GrowthTracker;
using mlt::watch::ShardMask;

namespace {

constexpr std::uint64_t block_size = 32;
constexpr std::uint64_t scan_ms = 1000;

// One scan: the counted blocks and the shards it skipped.
struct Step {
    std::uint64_t blocks;
    std::vector<std::size_t> missing{};
};

ShardMask mask_of(const std::vector<std::size_t>& shards) {
    ShardMask mask;
    for (const std::size_t shard : shards) {
        mask.set(shard);
    }
    return mask;
}

class History {
public:
    explicit History(GrowthLimits limits = {}) : limits_(limits) {}

    GroupState add(std::initializer_list<Step> steps) {
        for (const Step& step : steps) {
            uptime_ms_ += scan_ms;
            history_.add({step.blocks, step.blocks * block_size, mask_of(step.missing), uptime_ms_},
                         limits_);
        }
        return history_.state();
    }
    const Growth& growth() const { return history_.growth(); }

private:
    GrowthLimits limits_;
    GroupHistory history_;
    std::uint64_t uptime_ms_ = 0;
};

}  // namespace

TEST(GrowthRule, ReportsThreeGrowingScansInARow) {
    History history;
    EXPECT_EQ(history.add({{100}, {110}, {120}}), GroupState::never_reported);
    EXPECT_EQ(history.add({{130}}), GroupState::growing);
    EXPECT_EQ(history.growth().blocks, 30u);
    EXPECT_EQ(history.growth().bytes, 30 * static_cast<std::int64_t>(block_size));
    EXPECT_EQ(history.growth().grown_scans, 3u);
    EXPECT_EQ(history.growth().scans, 3u);
    EXPECT_EQ(history.growth().end_ms - history.growth().start_ms, 3 * scan_ms);
}

TEST(GrowthRule, ASteadyScanBreaksTheRow) {
    History history;
    EXPECT_EQ(history.add({{100}, {110}, {120}, {120}, {130}, {140}}), GroupState::never_reported);
    EXPECT_EQ(history.add({{150}}), GroupState::growing);
    EXPECT_EQ(history.growth().blocks, 30u);
}

TEST(GrowthRule, NeedsTenBlocksOrOneKilobyte) {
    History few_blocks;
    EXPECT_EQ(few_blocks.add({{1}, {2}, {3}, {4}, {5}}), GroupState::never_reported);
    // The row goes on until the total is large enough.
    EXPECT_EQ(few_blocks.add({{6}, {7}, {8}, {9}, {10}}), GroupState::never_reported);
    EXPECT_EQ(few_blocks.add({{11}}), GroupState::growing);

    GroupHistory large_blocks;
    for (std::uint64_t blocks = 1; blocks <= 4; ++blocks) {
        large_blocks.add({blocks, blocks * 400, {}, blocks}, {});
    }
    EXPECT_EQ(large_blocks.state(), GroupState::growing);
}

TEST(GrowthRule, EndsWhenItShrinksOrStaysSteady) {
    History shrinking;
    shrinking.add({{100}, {110}, {120}, {130}});
    EXPECT_EQ(shrinking.add({{129}}), GroupState::shrunk);
    EXPECT_EQ(shrinking.growth().blocks, 30u);

    History steady;
    steady.add({{100}, {110}, {120}, {130}});
    EXPECT_EQ(steady.add({{130}, {130}}), GroupState::growing);
    EXPECT_EQ(steady.growth().grown_scans, 3u);
    EXPECT_EQ(steady.growth().scans, 5u);
    EXPECT_EQ(steady.add({{130}}), GroupState::steady);
}

TEST(GrowthRule, ReportsAgainAfterAnEnd) {
    History history;
    history.add({{100}, {110}, {120}, {130}, {50}});
    EXPECT_EQ(history.add({{60}, {70}}), GroupState::shrunk);
    EXPECT_EQ(history.add({{80}}), GroupState::growing);
    EXPECT_EQ(history.growth().blocks, 30u);
}

TEST(GrowthRule, ACompleteScanAfterAnIncompleteOneIsNoGrowth) {
    // The incomplete 110 grew, the complete 150 may only have found the missing shard again.
    History history;
    EXPECT_EQ(history.add({{100}, {110, {5}}, {150}, {150}}), GroupState::never_reported);
    EXPECT_EQ(history.add({{160}, {170}}), GroupState::never_reported);

    // Without the steady scan, the row keeps its one growth from before.
    History without_steady_scan;
    EXPECT_EQ(without_steady_scan.add({{100}, {110, {5}}, {150}, {160}}),
              GroupState::never_reported);
    EXPECT_EQ(without_steady_scan.add({{170}}), GroupState::growing);
    EXPECT_EQ(without_steady_scan.growth().blocks, 30u);
    EXPECT_EQ(without_steady_scan.growth().grown_scans, 3u);
    EXPECT_EQ(without_steady_scan.growth().scans, 4u);
}

TEST(GrowthRule, GrowthCountsWhenTheScanSkipsMore) {
    History history;
    EXPECT_EQ(history.add({{100, {5}}, {110, {5, 6}}, {120, {5, 6, 7}}, {130, {5, 6, 7}}}),
              GroupState::growing);
}

TEST(GrowthRule, AShardThatStaysLockedDoesNotHideALeak) {
    History history;
    EXPECT_EQ(history.add({{100, {5}}, {110, {5}}, {120, {5}}, {130, {5}}}), GroupState::growing);
    EXPECT_EQ(history.add({{120, {5}}}), GroupState::shrunk);
}

TEST(GrowthRule, FewerBlocksInAnIncompleteScanSettleNothing) {
    History history;
    history.add({{100}, {110}, {120}, {130}});
    // Neither a shrink nor a steady scan; the mark stays at the complete 130.
    EXPECT_EQ(history.add({{90, {5}}, {90, {5}}, {90, {5}}, {90, {5}}}), GroupState::growing);
    EXPECT_EQ(history.add({{130, {5}}, {130, {5}}, {130, {5}}}), GroupState::growing);
    EXPECT_EQ(history.add({{130}, {130}, {90, {5}}}), GroupState::growing);
    EXPECT_EQ(history.add({{130}}), GroupState::steady);
}

TEST(GrowthRule, AScanThatReadsOtherShardsMovesTheMark) {
    History history;
    // Each scan skips another shard, so no two of them can be compared.
    EXPECT_EQ(history.add({{100, {1}}, {110, {2}}, {120, {3}}, {130, {4}}, {140, {5}}}),
              GroupState::never_reported);
    // The mark is the last scan by now, not the first.
    EXPECT_EQ(history.add({{141, {5}}, {142, {5}}, {152, {5}}}), GroupState::growing);
    EXPECT_EQ(history.growth().blocks, 12u);
}

TEST(GrowthRule, FewerBlocksWithMoreShardsReadIsAShrink) {
    History history;
    history.add({{100, {5}}, {110, {5}}, {120, {5}}, {130, {5}}});
    EXPECT_EQ(history.add({{125}}), GroupState::shrunk);
}

TEST(GrowthTracker, LeavesTheFirstScanOut) {
    GrowthTracker tracker({3, 10, 1024});
    EXPECT_EQ(tracker.needed_scan_count(), 5u);
    for (std::uint64_t scan = 1; scan <= 4; ++scan) {
        tracker.add_scan({{7, scan * 10, scan * 320}}, {}, scan * scan_ms);
    }
    EXPECT_FALSE(tracker.has_enough_scans());
    EXPECT_TRUE(tracker.stacks_in(GroupState::growing).empty());
    tracker.add_scan({{7, 50, 1600}}, {}, 5 * scan_ms);
    EXPECT_TRUE(tracker.has_enough_scans());
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{7}));
}

TEST(GrowthTracker, ANewStackGrowsFromNothingAndAGoneOneShrinks) {
    GrowthTracker tracker({3, 10, 1024});
    tracker.add_scan({}, {}, 1);
    tracker.add_scan({}, {}, 2);
    tracker.add_scan({{1, 10, 100}, {2, 10, 200}}, {}, 3);
    tracker.add_scan({{1, 20, 200}, {2, 20, 400}}, {}, 4);
    tracker.add_scan({{1, 30, 300}, {2, 30, 600}}, {}, 5);
    // The larger growth in bytes comes first.
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{2, 1}));
    EXPECT_EQ(tracker.history(1).growth().blocks, 30u);
    tracker.add_scan({{2, 40, 800}}, {}, 6);
    EXPECT_EQ(tracker.stacks_in(GroupState::growing), (std::vector<std::uint32_t>{2}));
    EXPECT_EQ(tracker.stacks_in(GroupState::shrunk), (std::vector<std::uint32_t>{1}));
}

TEST(GrowthTracker, ANewStackAfterAnIncompleteScanIsNotSureToBeNew) {
    GrowthTracker tracker({1, 1, 1});
    tracker.add_scan({}, {}, 1);
    tracker.add_scan({}, mask_of({5}), 2);
    // Its blocks may have been in the skipped shard before.
    tracker.add_scan({{1, 10, 100}}, {}, 3);
    EXPECT_TRUE(tracker.stacks_in(GroupState::growing).empty());
    tracker.add_scan({{1, 20, 200}}, {}, 4);
    EXPECT_EQ(tracker.stacks_in(GroupState::growing).size(), 1u);
}
