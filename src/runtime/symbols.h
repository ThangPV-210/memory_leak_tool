#pragma once

#include <cstdint>

namespace mlt::runtime {

// Strings are never freed; an unknown part is an empty string, never nullptr.
struct ResolvedFrame {
    const char* module_name;
    const char* function;
    const char* file;
    std::uint32_t line;
    // Offset from the module base, or the raw address when no module contains it.
    std::uintptr_t offset;
    // mlt, CRT, STL or Windows code rather than the user's own.
    bool is_library;
};

// Holds the DbgHelp lock for its lifetime; never create one under the loader lock.
class SymbolSession {
public:
    SymbolSession();
    ~SymbolSession();
    SymbolSession(const SymbolSession&) = delete;
    SymbolSession& operator=(const SymbolSession&) = delete;

    ResolvedFrame resolve(const void* frame);
};

}  // namespace mlt::runtime
