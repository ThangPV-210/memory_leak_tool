#include "command_line.h"

#include <cstddef>
#include <filesystem>
#include <system_error>

namespace mlt::watch {

namespace {

// About 24 days. Windows waits take 32-bit milliseconds.
constexpr std::uint64_t max_interval_ms = 0x7fffffff;
constexpr std::uint64_t max_limit = 1'000'000'000;
// mlt_watch keeps three times as many readings of each stack.
constexpr std::uint64_t max_samples = 100;

bool parse_number(const std::wstring& text, std::uint64_t highest, std::uint64_t& number) {
    if (text.empty()) {
        return false;
    }
    std::uint64_t value = 0;
    for (const wchar_t ch : text) {
        if (ch < L'0' || ch > L'9') {
            return false;
        }
        value = value * 10 + static_cast<std::uint64_t>(ch - L'0');
        if (value > highest) {
            return false;
        }
    }
    number = value;
    return value != 0;
}

bool set_value(const std::wstring& name, const std::wstring& value, Settings& settings) {
    std::uint64_t number = 0;
    if (name == L"--out") {
        settings.out_path = value;
        return !value.empty();
    }
    if (name == L"--interval") {
        const bool is_valid = parse_number(value, max_interval_ms / 1000, number);
        settings.interval_ms = number * 1000;
        return is_valid;
    }
    if (name == L"--interval-ms") {
        return parse_number(value, max_interval_ms, settings.interval_ms);
    }
    if (name == L"--samples") {
        const bool is_valid = parse_number(value, max_samples, number);
        settings.limits.samples = static_cast<std::uint32_t>(number);
        return is_valid;
    }
    return parse_number(
        value, max_limit,
        name == L"--min-blocks" ? settings.limits.min_blocks : settings.limits.min_bytes);
}

bool takes_value(const std::wstring& name) {
    for (const wchar_t* const known : {L"--interval", L"--interval-ms", L"--samples",
                                       L"--min-blocks", L"--min-bytes", L"--out"}) {
        if (name == known) {
            return true;
        }
    }
    return false;
}

void append_quoted(std::wstring& line, const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        line += argument;
        return;
    }
    line += L'"';
    std::size_t backslash_count = 0;
    for (const wchar_t ch : argument) {
        if (ch == L'\\') {
            ++backslash_count;
            continue;
        }
        // Backslashes only count as escapes right before a quote.
        line.append(ch == L'"' ? backslash_count * 2 + 1 : backslash_count, L'\\');
        line += ch;
        backslash_count = 0;
    }
    line.append(backslash_count * 2, L'\\');
    line += L'"';
}

}  // namespace

std::wstring parse_arguments(const std::vector<std::wstring>& arguments, Settings& settings) {
    std::size_t index = 0;
    for (; index < arguments.size() && arguments[index].substr(0, 1) == L"-"; ++index) {
        const std::wstring& name = arguments[index];
        if (name == L"--") {
            ++index;
            break;
        }
        if (name == L"--help" || name == L"-h") {
            settings.wants_help = true;
            return {};
        }
        if (name == L"--fail-on-growth") {
            settings.fails_on_growth = true;
            continue;
        }
        if (!takes_value(name)) {
            return L"unknown option '" + name + L"'";
        }
        if (++index == arguments.size()) {
            return L"no value for " + name;
        }
        if (!set_value(name, arguments[index], settings)) {
            return L"invalid value '" + arguments[index] + L"' for " + name;
        }
    }
    settings.command.assign(arguments.begin() + static_cast<std::ptrdiff_t>(index),
                            arguments.end());
    return settings.command.empty() ? L"no program to run" : L"";
}

std::wstring find_program(const std::wstring& name) {
    // A bare name is looked up in the PATH.
    if (name.find_first_of(L"\\/") == std::wstring::npos) {
        return name;
    }
    std::error_code error;
    std::filesystem::path path = std::filesystem::absolute(name, error);
    if (error) {
        return name;
    }
    // A directory may have the name of the program without its extension.
    if (!std::filesystem::is_regular_file(path, error)) {
        path += L".exe";
    }
    return std::filesystem::is_regular_file(path, error) ? path.wstring() : name;
}

std::wstring make_command_line(const std::vector<std::wstring>& arguments) {
    std::wstring line;
    for (const std::wstring& argument : arguments) {
        if (!line.empty()) {
            line += L' ';
        }
        append_quoted(line, argument);
    }
    return line;
}

}  // namespace mlt::watch
