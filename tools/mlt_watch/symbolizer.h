#pragma once

#define NOMINMAX
#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/watch_reader.h"

namespace mlt::watch {

// UTF-8 text; an unknown part is empty.
struct SourceFrame {
    // file.cpp(12) function, module!function, module+0xOFFSET or the address.
    std::string text;
    std::string file;
    std::uint32_t line = 0;
    // mlt, CRT, STL or Windows code rather than the user's own.
    bool is_library = false;
};

// Finds the source lines of a program's stacks from its files on disk, so it works after the
// program has ended too.
class Symbolizer {
public:
    // The handle only names the DbgHelp session.
    explicit Symbolizer(HANDLE process);
    ~Symbolizer();
    Symbolizer(const Symbolizer&) = delete;
    Symbolizer& operator=(const Symbolizer&) = delete;

    // Call it for each scan: a stack belongs to the modules that were loaded with it.
    void add_scan(const core::WatchScan& scan);
    std::vector<SourceFrame> resolve(std::uint32_t stack_id);

private:
    struct Module {
        std::uint64_t base;
        std::uint64_t size;
        std::wstring path;
        bool is_loaded = false;
        bool is_library = false;

        bool holds(std::uint64_t address) const { return address - base < size; }
    };
    struct StackFrame {
        std::uint64_t address;
        // no_module when no known module holds the address.
        std::size_t module_index;
    };
    static constexpr std::size_t no_module = SIZE_MAX;

    void add_module(const core::WatchModule& module);
    std::size_t find_module(std::uint64_t address) const;
    void load(Module& module);
    SourceFrame resolve_frame(const StackFrame& frame);

    HANDLE process_;
    bool is_ready_;
    std::wstring windows_dir_;
    // Later ones replace earlier ones at the same addresses.
    std::vector<Module> modules_;
    std::unordered_map<std::uint32_t, std::vector<StackFrame>> stacks_;
};

std::string to_utf8(const std::wstring& text);

}  // namespace mlt::watch
