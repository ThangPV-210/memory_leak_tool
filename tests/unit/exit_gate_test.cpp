#include "runtime/exit_gate.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

namespace mlt::runtime {
namespace {

class ExitGateTest : public ::testing::Test {
protected:
    void TearDown() override {
        exiting_thread_id = 0;
        record_gate_thread_id = 0;
        scan_waits_for_resizes = false;
    }
};

bool gets_past_gate() {
    HookSlot* const slot = try_enter_hook();
    if (slot != nullptr) {
        leave_record_hook(*slot);
    }
    return slot != nullptr;
}

TEST_F(ExitGateTest, OpenGateLetsEveryThreadPast) {
    bool passed = false;
    std::thread([&] { passed = gets_past_gate(); }).join();
    EXPECT_TRUE(passed);
    EXPECT_TRUE(close_exit_gate(false));
}

TEST_F(ExitGateTest, ClosedGateTurnsOtherThreadsAwayWithoutHoldingThem) {
    ASSERT_TRUE(close_exit_gate(false));
    bool passed = true;
    const ULONGLONG start = GetTickCount64();
    std::thread([&] { passed = gets_past_gate(); }).join();
    EXPECT_FALSE(passed);
    EXPECT_LT(GetTickCount64() - start, 500u);
    EXPECT_TRUE(gets_past_gate());
    // Neither attempt is still counted.
    EXPECT_TRUE(close_exit_gate(false));
}

TEST_F(ExitGateTest, ClosingWaitsForThreadsThatGotPast) {
    HookSlot* const slot = try_enter_hook();
    ASSERT_NE(slot, nullptr);
    EXPECT_FALSE(close_exit_gate(false));
    leave_record_hook(*slot);
    EXPECT_TRUE(close_exit_gate(false));
}

// A DLL may resize a block for any time, so only the scan waits, and never for long.
TEST_F(ExitGateTest, OnlyClosingForTheScanWaitsForResizes) {
    HookSlot& slot = current_hook_slot();
    ++slot.active_resizes;
    EXPECT_TRUE(close_exit_gate(false));
    EXPECT_TRUE(close_record_gate(0));
    std::atomic<bool> is_resized{false};
    std::thread resizer([&] {
        Sleep(100);
        is_resized = true;
        --slot.active_resizes;
    });
    close_exit_gate_for_scan(false);
    EXPECT_TRUE(is_resized);
    resizer.join();
}

TEST_F(ExitGateTest, RecordGateTurnsAwayOnlyTheHooksOfWindowsDlls) {
    ASSERT_TRUE(close_record_gate(0));
    bool passed = true;
    const ULONGLONG start = GetTickCount64();
    std::thread([&] {
        passed = gets_past_gate();
        leave_hook(enter_hook());
    }).join();
    EXPECT_FALSE(passed);
    EXPECT_LT(GetTickCount64() - start, 500u);
    EXPECT_TRUE(gets_past_gate());
}

TEST_F(ExitGateTest, RecordGateWaitsForItsOwnCallsOnly) {
    HookSlot& other_call = enter_hook();
    EXPECT_TRUE(close_record_gate(0));
    leave_hook(other_call);
    HookSlot* const slot = try_enter_hook();
    ASSERT_NE(slot, nullptr);
    EXPECT_FALSE(close_record_gate(GetTickCount64() + 50));
    leave_record_hook(*slot);
    EXPECT_TRUE(close_record_gate(0));
}

}  // namespace
}  // namespace mlt::runtime
