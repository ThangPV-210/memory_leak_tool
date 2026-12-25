#pragma once

#include <windows.h>

#include <dbghelp.h>

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace mlt::test {

inline int count(const std::string& text, const std::string& part) {
    int found = 0;
    for (std::size_t start = 0; (start = text.find(part, start)) != std::string::npos; ++start) {
        ++found;
    }
    return found;
}

enum class BusyReport { wrong, exact, with_held_blocks };

// Checks the report of static_crt_busy_exit. Its two leaks must be there. The thread that Windows
// kills at exit may add what it held: one block with allocate, blocks of the CRT with setlocale.
class BusyReportCheck {
public:
    BusyReportCheck(const std::string& program, const std::string& work)
        : program_name_(program.substr(program.find_last_of("\\/") + 1)), work_(work) {
        SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
        SymInitialize(symbols_, nullptr, FALSE);
        SymLoadModuleEx(symbols_, nullptr, program.c_str(), nullptr, load_address, 0, nullptr, 0);
        malloc_line_ = find_line("block = std::malloc(100)");
        realloc_line_ = find_line("block = std::realloc(block, 5000)");
        setlocale_line_ = find_line("std::setlocale(LC_ALL, round");
    }
    ~BusyReportCheck() { SymCleanup(symbols_); }
    BusyReportCheck(const BusyReportCheck&) = delete;
    BusyReportCheck& operator=(const BusyReportCheck&) = delete;

    BusyReport check(const std::string& text) const {
        const bool is_provisional =
            count(text, "[mlt] provisional exit report, taken before DLL ") != 0;
        if (!is_provisional &&
            count(text, "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====") == 1) {
            return BusyReport::exact;
        }
        const std::vector<Leak> leaks = read_leaks(text);
        if (!has_right_totals(text, leaks) ||
            count_known(leaks, 40, " plugin_leak_block <- ") != 1 ||
            count_known(leaks, 24, " main") != 1) {
            return BusyReport::wrong;
        }
        std::size_t known_count = 2;
        if (is_provisional) {
            // It also lists the block that a DLL destructor would have freed.
            if (work_ != "setlocale" ||
                count(text, "because a terminated thread holds a lock\n") != 1 ||
                count_known(leaks, 48, " plugin_keep_block <- ") != 1) {
                return BusyReport::wrong;
            }
            ++known_count;
        }
        std::size_t held_count = 0;
        for (const Leak& leak : leaks) {
            held_count += is_held_by_thread(leak) ? 1 : 0;
        }
        if (leaks.size() != known_count + held_count || (work_ != "setlocale" && held_count > 1)) {
            return BusyReport::wrong;
        }
        // A provisional report is from before the kill, so its held blocks do not count.
        return is_provisional ? BusyReport::exact : BusyReport::with_held_blocks;
    }

private:
    struct Leak {
        std::uint64_t bytes = 0;
        std::uint64_t blocks = 0;
        bool is_unsure = false;
        std::string stack;
    };

    static constexpr DWORD64 load_address = 0x10000000;

    // Zero unless exactly one line has the text.
    static unsigned long find_line(const char* text) {
        std::ifstream source(BUSY_EXIT_SOURCE);
        unsigned long found = 0;
        unsigned long number = 0;
        int found_count = 0;
        for (std::string line; std::getline(source, line);) {
            ++number;
            if (line.find(text) != std::string::npos) {
                found = number;
                ++found_count;
            }
        }
        return found_count == 1 ? found : 0;
    }

    static std::uint64_t read_number(const std::string& text, std::size_t start) {
        std::uint64_t number = 0;
        for (; start < text.size() && (text[start] == ',' || std::isdigit(text[start])); ++start) {
            number = text[start] == ',' ? number : number * 10 + (text[start] - '0');
        }
        return number;
    }

    static std::vector<Leak> read_leaks(const std::string& text) {
        const std::string mark = ": warning MLT001: ";
        std::vector<Leak> leaks;
        for (std::size_t start = 0; (start = text.find(mark, start)) != std::string::npos;) {
            start += mark.size();
            const std::size_t line_end = text.find('\n', start);
            const std::size_t stack_end = text.find('\n', line_end + 1);
            const std::string line = text.substr(start, line_end - start);
            Leak leak;
            leak.bytes = read_number(line, 0);
            leak.blocks = read_number(line, line.find(" in ") + 4);
            leak.is_unsure = line.find("; may belong to the C runtime") != std::string::npos;
            leak.stack = text.substr(line_end + 1, stack_end - line_end - 1);
            leaks.push_back(leak);
        }
        return leaks;
    }

    static bool has_right_totals(const std::string& text, const std::vector<Leak>& leaks) {
        const std::string mark = "==== mlt: ";
        const std::size_t header = text.find(mark);
        if (count(text, mark) != 1) {
            return false;
        }
        std::uint64_t blocks = 0;
        std::uint64_t bytes = 0;
        for (const Leak& leak : leaks) {
            blocks += leak.blocks;
            bytes += leak.bytes;
        }
        const std::size_t summary = text.find("\nSummary: ");
        return read_number(text, header + mark.size()) == leaks.size() &&
               read_number(text, text.find("groups, ", header) + 8) == blocks &&
               read_number(text, text.find("blocks, ", header) + 8) == bytes &&
               summary != std::string::npos && read_number(text, summary + 10) == bytes;
    }

    static int count_known(const std::vector<Leak>& leaks, std::uint64_t bytes, const char* frame) {
        int found = 0;
        for (const Leak& leak : leaks) {
            found += !leak.is_unsure && leak.blocks == 1 && leak.bytes == bytes &&
                             leak.stack.find(frame) != std::string::npos
                         ? 1
                         : 0;
        }
        return found;
    }

    bool is_held_by_thread(const Leak& leak) const {
        if (work_ == "setlocale") {
            return leak.is_unsure && has_line(leak.stack, setlocale_line_);
        }
        // A block that is resized while the process ends keeps its first stack.
        return leak.blocks == 1 && ((leak.bytes == 100 && has_line(leak.stack, malloc_line_)) ||
                                    (leak.bytes == 5000 && (has_line(leak.stack, malloc_line_) ||
                                                            has_line(leak.stack, realloc_line_))));
    }

    // mlt prints module+0xOFFSET for frames that it first sees after it has loaded the symbols.
    bool has_line(const std::string& stack, unsigned long line_number) const {
        if (line_number == 0) {
            return false;
        }
        if (stack.find("static_crt_busy_exit.cpp(" + std::to_string(line_number) + ")") !=
            std::string::npos) {
            return true;
        }
        const std::string mark = program_name_ + "+0x";
        for (std::size_t start = 0; (start = stack.find(mark, start)) != std::string::npos;) {
            start += mark.size();
            // A return address can already belong to the next line.
            const DWORD64 offset = std::strtoull(stack.c_str() + start, nullptr, 16) - 1;
            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof(line);
            DWORD column = 0;
            if (SymGetLineFromAddr64(symbols_, load_address + offset, &column, &line) &&
                line.LineNumber == line_number &&
                std::strstr(line.FileName, "static_crt_busy_exit.cpp") != nullptr) {
                return true;
            }
        }
        return false;
    }

    HANDLE symbols_ = GetCurrentProcess();
    std::string program_name_;
    std::string work_;
    unsigned long malloc_line_ = 0;
    unsigned long realloc_line_ = 0;
    unsigned long setlocale_line_ = 0;
};

}  // namespace mlt::test
