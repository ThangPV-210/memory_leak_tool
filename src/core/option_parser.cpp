#include "core/option_parser.h"

#include <charconv>
#include <limits>

#include "core/stack_depot.h"

namespace mlt::core {

namespace {

bool parse_bool(std::string_view value, bool& result) {
    if (value == "1" || value == "true" || value == "yes") {
        result = true;
        return true;
    }
    if (value == "0" || value == "false" || value == "no") {
        result = false;
        return true;
    }
    return false;
}

// from_chars rejects '+', whitespace, and '-' for unsigned types.
template <class Number>
bool parse_number(std::string_view value, Number min_value, Number max_value, Number& result) {
    const char* const last = value.data() + value.size();
    Number parsed{};
    const auto [end, error] = std::from_chars(value.data(), last, parsed);
    if (error != std::errc{} || end != last || parsed < min_value || parsed > max_value) {
        return false;
    }
    result = parsed;
    return true;
}

template <class Number>
bool parse_full_range(std::string_view value, Number& result) {
    return parse_number(value, std::numeric_limits<Number>::min(),
                        std::numeric_limits<Number>::max(), result);
}

bool parse_report(std::string_view value, ReportFormat& result) {
    if (value == "text") {
        result = ReportFormat::text;
        return true;
    }
    if (value == "msbuild") {
        result = ReportFormat::msbuild;
        return true;
    }
    return false;
}

bool parse_color(std::string_view value, ColorMode& result) {
    if (value == "auto") {
        result = ColorMode::automatic;
        return true;
    }
    bool forced = false;
    if (!parse_bool(value, forced)) {
        return false;
    }
    result = forced ? ColorMode::always : ColorMode::never;
    return true;
}

}  // namespace

OptionStatus set_option(Options& options, std::string_view key, std::string_view value) {
    bool parsed = false;
    if (key == "enabled") {
        parsed = parse_bool(value, options.enabled);
    } else if (key == "stack_depth") {
        parsed = parse_number(value, std::uint32_t{0}, max_stack_depth, options.stack_depth);
    } else if (key == "max_groups") {
        parsed = parse_full_range(value, options.max_groups);
    } else if (key == "min_bytes") {
        parsed = parse_full_range(value, options.min_bytes);
    } else if (key == "report") {
        parsed = parse_report(value, options.report);
    } else if (key == "debugger_output") {
        parsed = parse_bool(value, options.debugger_output);
    } else if (key == "color") {
        parsed = parse_color(value, options.color);
    } else if (key == "exitcode") {
        parsed = parse_full_range(value, options.exitcode);
    } else if (key == "break_on_alloc") {
        parsed = parse_full_range(value, options.break_on_alloc);
    } else if (key == "hook_system_modules") {
        parsed = parse_bool(value, options.hook_system_modules);
    } else if (key == "quiet") {
        parsed = parse_bool(value, options.quiet);
    } else if (key == "crt_blocks") {
        parsed = parse_bool(value, options.crt_blocks);
    } else {
        return OptionStatus::unknown_key;
    }
    return parsed ? OptionStatus::ok : OptionStatus::invalid_value;
}

std::size_t parse_options(std::string_view text, Options& options, OptionErrorFn on_error,
                          void* context) {
    std::size_t error_count = 0;
    while (!text.empty()) {
        const std::size_t separator = text.find(':');
        const std::string_view item = text.substr(0, separator);
        text =
            separator == std::string_view::npos ? std::string_view{} : text.substr(separator + 1);
        if (item.empty()) {
            continue;
        }
        OptionError error{OptionStatus::missing_equals, item, {}};
        const std::size_t equals = item.find('=');
        if (equals != std::string_view::npos) {
            error.key = item.substr(0, equals);
            error.value = item.substr(equals + 1);
            error.status = set_option(options, error.key, error.value);
        }
        if (error.status != OptionStatus::ok) {
            ++error_count;
            if (on_error != nullptr) {
                on_error(error, context);
            }
        }
    }
    return error_count;
}

}  // namespace mlt::core
