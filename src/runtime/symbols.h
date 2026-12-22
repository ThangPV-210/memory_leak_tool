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

// Holds the DbgHelp lock for its lifetime; only a cache_only session may run under the loader lock.
class SymbolSession {
public:
    // A cache_only session never calls DbgHelp: frames resolved earlier keep file(line),
    // the rest show module+0xOFFSET.
    explicit SymbolSession(bool cache_only = false);
    ~SymbolSession();
    SymbolSession(const SymbolSession&) = delete;
    SymbolSession& operator=(const SymbolSession&) = delete;

    ResolvedFrame resolve(const void* frame);

private:
    bool cache_only_;
};

// See reclaim_lock; false when a killed thread left the DbgHelp lock held.
bool reclaim_symbol_lock();

}  // namespace mlt::runtime
