#include <gtest/gtest.h>

#include "runtime/fill_tracker.h"

using mlt::runtime::FillTracker;

TEST(FillTracker, NeedsOneClearAfterFinishedFill) {
    FillTracker tracker;
    EXPECT_FALSE(tracker.take_needs_clear());
    tracker.begin_fill();
    tracker.end_fill();
    EXPECT_TRUE(tracker.take_needs_clear());
    EXPECT_FALSE(tracker.take_needs_clear());
}

// The entry may be written before, between or after the clears that overlap the fill.
TEST(FillTracker, RunningFillNeedsEveryClear) {
    FillTracker tracker;
    tracker.begin_fill();
    EXPECT_TRUE(tracker.take_needs_clear());
    EXPECT_TRUE(tracker.take_needs_clear());
    tracker.end_fill();
    EXPECT_TRUE(tracker.take_needs_clear());
    EXPECT_FALSE(tracker.take_needs_clear());
}

TEST(FillTracker, OneFillEndingKeepsTheOtherRunning) {
    FillTracker tracker;
    tracker.begin_fill();
    tracker.begin_fill();
    tracker.end_fill();
    EXPECT_TRUE(tracker.take_needs_clear());
    EXPECT_TRUE(tracker.take_needs_clear());
    tracker.end_fill();
    EXPECT_TRUE(tracker.take_needs_clear());
    EXPECT_FALSE(tracker.take_needs_clear());
}
