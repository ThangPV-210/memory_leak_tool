#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::core {

enum class ReportFormat { text, msbuild };
enum class ColorMode { automatic, never, always };

struct Options {
    bool enabled = true;
    std::uint32_t stack_depth = 16;
    std::uint32_t max_groups = 50;
    std::uint64_t min_bytes = 0;
    ReportFormat report = ReportFormat::text;
    bool debugger_output = true;
    ColorMode color = ColorMode::automatic;
    int exitcode = 0;
    std::uint64_t break_on_alloc = 0;
    bool hook_system_modules = false;
    bool quiet = false;
    bool crt_blocks = false;
};

enum class OptionStatus { ok, missing_equals, unknown_key, invalid_value };

struct OptionError {
    OptionStatus status;
    std::string_view key;
    std::string_view value;
};

using OptionErrorFn = void (*)(const OptionError& error, void* context);

// Leaves the option unchanged unless the result is ok.
OptionStatus set_option(Options& options, std::string_view key, std::string_view value);
// Parses "k=v:k=v", applies every valid pair, and returns the number of bad items.
std::size_t parse_options(std::string_view text, Options& options, OptionErrorFn on_error = nullptr,
                          void* context = nullptr);

}  // namespace mlt::core
