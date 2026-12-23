#include <gtest/gtest.h>

#include <climits>
#include <string_view>
#include <vector>

#include "core/option_parser.h"

using mlt::core::ColorMode;
using mlt::core::OptionError;
using mlt::core::Options;
using mlt::core::OptionStatus;
using mlt::core::parse_options;
using mlt::core::ReportFormat;
using mlt::core::set_option;

namespace {

struct RecordedErrors {
    std::vector<OptionError> errors;

    static void record(const OptionError& error, void* context) {
        static_cast<RecordedErrors*>(context)->errors.push_back(error);
    }
};

}  // namespace

TEST(OptionParser, DefaultsMatchPlan) {
    const Options options;
    EXPECT_TRUE(options.enabled);
    EXPECT_EQ(options.stack_depth, 16u);
    EXPECT_EQ(options.max_groups, 50u);
    EXPECT_EQ(options.min_bytes, 0u);
    EXPECT_EQ(options.report, ReportFormat::text);
    EXPECT_TRUE(options.debugger_output);
    EXPECT_EQ(options.color, ColorMode::automatic);
    EXPECT_EQ(options.exitcode, 0);
    EXPECT_EQ(options.break_on_alloc, 0u);
    EXPECT_FALSE(options.hook_system_modules);
    EXPECT_FALSE(options.quiet);
    EXPECT_FALSE(options.crt_blocks);
}

TEST(OptionParser, ParsesEveryKey) {
    Options options;
    const std::size_t error_count = parse_options(
        "enabled=0:stack_depth=32:max_groups=10:min_bytes=100:report=msbuild:debugger_output=0:"
        "color=1:exitcode=3:break_on_alloc=42:hook_system_modules=1:quiet=1:"
        "crt_blocks=1",
        options);
    EXPECT_EQ(error_count, 0u);
    EXPECT_FALSE(options.enabled);
    EXPECT_EQ(options.stack_depth, 32u);
    EXPECT_EQ(options.max_groups, 10u);
    EXPECT_EQ(options.min_bytes, 100u);
    EXPECT_EQ(options.report, ReportFormat::msbuild);
    EXPECT_FALSE(options.debugger_output);
    EXPECT_EQ(options.color, ColorMode::always);
    EXPECT_EQ(options.exitcode, 3);
    EXPECT_EQ(options.break_on_alloc, 42u);
    EXPECT_TRUE(options.hook_system_modules);
    EXPECT_TRUE(options.quiet);
    EXPECT_TRUE(options.crt_blocks);
}

TEST(OptionParser, ReportsUnknownKey) {
    Options options;
    RecordedErrors recorded;
    EXPECT_EQ(parse_options("colour=1", options, &RecordedErrors::record, &recorded), 1u);
    ASSERT_EQ(recorded.errors.size(), 1u);
    EXPECT_EQ(recorded.errors[0].status, OptionStatus::unknown_key);
    EXPECT_EQ(recorded.errors[0].key, "colour");
    EXPECT_EQ(recorded.errors[0].value, "1");
    EXPECT_EQ(options.color, ColorMode::automatic);
}

TEST(OptionParser, ReportsInvalidValueAndKeepsDefault) {
    Options options;
    RecordedErrors recorded;
    EXPECT_EQ(parse_options("stack_depth=abc:enabled=2:min_bytes=12kb", options,
                            &RecordedErrors::record, &recorded),
              3u);
    ASSERT_EQ(recorded.errors.size(), 3u);
    for (const OptionError& error : recorded.errors) {
        EXPECT_EQ(error.status, OptionStatus::invalid_value);
    }
    EXPECT_EQ(recorded.errors[0].key, "stack_depth");
    EXPECT_EQ(recorded.errors[0].value, "abc");
    EXPECT_EQ(options.stack_depth, 16u);
    EXPECT_TRUE(options.enabled);
    EXPECT_EQ(options.min_bytes, 0u);
}

TEST(OptionParser, RejectsOutOfRangeNumbers) {
    Options options;
    EXPECT_EQ(set_option(options, "stack_depth", "65"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "stack_depth", "+8"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "max_groups", "-1"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "max_groups", "4294967296"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "exitcode", "2147483648"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "exitcode", "-2147483649"), OptionStatus::invalid_value);
    EXPECT_EQ(set_option(options, "break_on_alloc", "18446744073709551616"),
              OptionStatus::invalid_value);
    EXPECT_EQ(options.stack_depth, 16u);
    EXPECT_EQ(options.max_groups, 50u);
    EXPECT_EQ(options.exitcode, 0);
    EXPECT_EQ(options.break_on_alloc, 0u);
    EXPECT_EQ(set_option(options, "stack_depth", "64"), OptionStatus::ok);
    EXPECT_EQ(set_option(options, "stack_depth", "0"), OptionStatus::ok);
    EXPECT_EQ(options.stack_depth, 0u);
}

TEST(OptionParser, ReportsItemWithoutEquals) {
    Options options;
    RecordedErrors recorded;
    EXPECT_EQ(parse_options("quiet", options, &RecordedErrors::record, &recorded), 1u);
    ASSERT_EQ(recorded.errors.size(), 1u);
    EXPECT_EQ(recorded.errors[0].status, OptionStatus::missing_equals);
    EXPECT_EQ(recorded.errors[0].key, "quiet");
    EXPECT_TRUE(recorded.errors[0].value.empty());
    EXPECT_FALSE(options.quiet);
}

TEST(OptionParser, AppliesValidPairsDespiteErrors) {
    Options options;
    RecordedErrors recorded;
    EXPECT_EQ(parse_options("quiet=1:colour=1:stack_depth=8:report", options,
                            &RecordedErrors::record, &recorded),
              2u);
    EXPECT_EQ(recorded.errors.size(), 2u);
    EXPECT_TRUE(options.quiet);
    EXPECT_EQ(options.stack_depth, 8u);
}

TEST(OptionParser, IgnoresEmptyItemsAndLastValueWins) {
    Options options;
    EXPECT_EQ(parse_options("::stack_depth=4::stack_depth=8:", options), 0u);
    EXPECT_EQ(options.stack_depth, 8u);
    EXPECT_EQ(parse_options("", options), 0u);
    EXPECT_EQ(options.stack_depth, 8u);
}

TEST(OptionParser, ParsesEnumValues) {
    Options options;
    EXPECT_EQ(set_option(options, "report", "msbuild"), OptionStatus::ok);
    EXPECT_EQ(options.report, ReportFormat::msbuild);
    EXPECT_EQ(set_option(options, "report", "text"), OptionStatus::ok);
    EXPECT_EQ(options.report, ReportFormat::text);
    EXPECT_EQ(set_option(options, "report", "json"), OptionStatus::invalid_value);
    EXPECT_EQ(options.report, ReportFormat::text);

    EXPECT_EQ(set_option(options, "color", "0"), OptionStatus::ok);
    EXPECT_EQ(options.color, ColorMode::never);
    EXPECT_EQ(set_option(options, "color", "yes"), OptionStatus::ok);
    EXPECT_EQ(options.color, ColorMode::always);
    EXPECT_EQ(set_option(options, "color", "auto"), OptionStatus::ok);
    EXPECT_EQ(options.color, ColorMode::automatic);
    EXPECT_EQ(set_option(options, "color", "always"), OptionStatus::invalid_value);
    EXPECT_EQ(options.color, ColorMode::automatic);
}

TEST(OptionParser, AcceptsBoolSpellings) {
    Options options;
    for (const std::string_view value : {"0", "false", "no"}) {
        options.enabled = true;
        EXPECT_EQ(set_option(options, "enabled", value), OptionStatus::ok) << value;
        EXPECT_FALSE(options.enabled) << value;
    }
    for (const std::string_view value : {"1", "true", "yes"}) {
        options.enabled = false;
        EXPECT_EQ(set_option(options, "enabled", value), OptionStatus::ok) << value;
        EXPECT_TRUE(options.enabled) << value;
    }
    for (const std::string_view value : {"TRUE", "Yes", "on", ""}) {
        options.enabled = false;
        EXPECT_EQ(set_option(options, "enabled", value), OptionStatus::invalid_value) << value;
        EXPECT_FALSE(options.enabled) << value;
    }
}

TEST(OptionParser, AcceptsNegativeExitcode) {
    Options options;
    EXPECT_EQ(set_option(options, "exitcode", "-1"), OptionStatus::ok);
    EXPECT_EQ(options.exitcode, -1);
    EXPECT_EQ(set_option(options, "exitcode", "-2147483648"), OptionStatus::ok);
    EXPECT_EQ(options.exitcode, INT_MIN);
    EXPECT_EQ(set_option(options, "exitcode", "2147483647"), OptionStatus::ok);
    EXPECT_EQ(options.exitcode, INT_MAX);
}
