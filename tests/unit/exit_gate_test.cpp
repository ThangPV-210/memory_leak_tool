#include "runtime/exit_gate.h"

#include <gtest/gtest.h>

#include <thread>

namespace mlt::runtime {
namespace {

class ExitGateTest : public ::testing::Test {
protected:
    void TearDown() override { exiting_thread_id = 0; }
};

bool gets_past_gate() {
    HookSlot* const slot = try_enter_hook();
    if (slot != nullptr) {
        leave_hook(*slot);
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
    leave_hook(*slot);
    EXPECT_TRUE(close_exit_gate(false));
}

}  // namespace
}  // namespace mlt::runtime
