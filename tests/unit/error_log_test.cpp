#include "core/error_log.h"

#include <gtest/gtest.h>

#include <memory>

namespace {

using mlt::core::ErrorCode;
using mlt::core::ErrorLog;
using mlt::core::max_logged_errors;
using mlt::core::MemoryError;

MemoryError make_error(ErrorCode code, std::uint32_t stack_id) {
    MemoryError error{};
    error.code = code;
    error.stack_id = stack_id;
    return error;
}

}  // namespace

TEST(ErrorLog, MergesRepeatsFromTheSamePlace) {
    const auto log = std::make_unique<ErrorLog>();
    EXPECT_TRUE(log->add(make_error(ErrorCode::double_free, 1)));
    EXPECT_FALSE(log->add(make_error(ErrorCode::double_free, 1)));
    ASSERT_EQ(log->size(), 1u);
    EXPECT_EQ(log->at(0).count, 2u);
    EXPECT_EQ(log->total_count(), 2u);
}

TEST(ErrorLog, KeepsOtherCodesAndStacksApart) {
    const auto log = std::make_unique<ErrorLog>();
    EXPECT_TRUE(log->add(make_error(ErrorCode::double_free, 1)));
    EXPECT_TRUE(log->add(make_error(ErrorCode::invalid_free, 1)));
    EXPECT_TRUE(log->add(make_error(ErrorCode::double_free, 2)));
    EXPECT_EQ(log->size(), 3u);
}

TEST(ErrorLog, KeepsOtherCallersApartWithoutStacks) {
    const auto log = std::make_unique<ErrorLog>();
    MemoryError error = make_error(ErrorCode::double_free, 0);
    EXPECT_TRUE(log->add(error));
    error.caller = &error;
    EXPECT_TRUE(log->add(error));
}

TEST(ErrorLog, CountsErrorsPastTheLimit) {
    const auto log = std::make_unique<ErrorLog>();
    for (std::uint32_t index = 0; index < max_logged_errors + 5; ++index) {
        EXPECT_EQ(log->add(make_error(ErrorCode::invalid_free, index + 1)),
                  index < max_logged_errors);
    }
    EXPECT_EQ(log->size(), max_logged_errors);
    EXPECT_EQ(log->dropped_count(), 5u);
    EXPECT_EQ(log->total_count(), max_logged_errors + 5);
}
