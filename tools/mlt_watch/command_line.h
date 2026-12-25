#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "growth_rule.h"

namespace mlt::watch {

struct Settings {
    std::uint64_t interval_ms = 60'000;
    GrowthLimits limits;
    std::wstring out_path;
    bool fails_on_growth = false;
    bool wants_help = false;
    // The program and its arguments.
    std::vector<std::wstring> command;
};

// Reads the arguments after the name of mlt_watch; returns what is wrong, or an empty string.
std::wstring parse_arguments(const std::vector<std::wstring>& arguments, Settings& settings);

// Windows runs a program below another directory only with backslashes and its extension.
std::wstring find_program(const std::wstring& name);

// Quotes the arguments so that the program splits them the same way again.
std::wstring make_command_line(const std::vector<std::wstring>& arguments);

}  // namespace mlt::watch
