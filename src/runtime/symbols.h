#pragma once

#include <cstdint>
#include <optional>

#include "core/crt_owner.h"
#include "core/module_list.h"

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

// The functions a frame runs: those inlined at its address, innermost first, then its own.
// Empty when the symbols are missing.
struct FrameCode {
    const core::CodeFrame* frames;
    std::uint32_t count;
};

enum class SymbolWait { until_free, never };

// Holds the DbgHelp lock for its lifetime; only a cache_only session may run under the loader lock.
class SymbolSession {
public:
    // A cache_only session never calls DbgHelp: frames resolved earlier keep file(line),
    // the rest show module+0xOFFSET.
    explicit SymbolSession(bool cache_only = false, SymbolWait wait = SymbolWait::until_free);
    ~SymbolSession();
    SymbolSession(const SymbolSession&) = delete;
    SymbolSession& operator=(const SymbolSession&) = delete;

    // False only when another session held the lock and this one must never wait.
    bool is_open() const { return is_open_; }
    // The Windows error that left DbgHelp without some modules, or without all of them.
    std::optional<std::uint32_t> error() const;
    // True once a frame had no lookup, because its DLL loaded after DbgHelp listed the modules.
    bool skipped_dll() const { return skipped_dll_; }
    ResolvedFrame resolve(const void* frame);
    FrameCode code_at(const void* frame);
    // True when the PDB made with the module is loaded, with its private symbols.
    bool has_pdb(core::ModuleEntry& module);
    // Resolves one frame per module; that loads its PDB, so later lookups there load no DLL.
    void load_module(const void* frame);
    // From here on DbgHelp is only asked about modules whose PDB is loaded.
    void stop_loading();

private:
    // Asks DbgHelp even for a cached frame, then caches it.
    ResolvedFrame look_up(const void* frame);

    bool is_open_;
    bool cache_only_;
    bool skipped_dll_ = false;
};

// Loads the DLLs DbgHelp needs before another thread can hold a CRT lock that they wait for.
void preload_dbghelp_imports();

// For the exit: false once a session of another thread has lasted for 10 seconds, which a stopped
// thread's never ends. From then on every call fails at once.
bool wait_for_symbol_lock();

// See reclaim_lock; false when a killed thread left the DbgHelp lock held.
bool reclaim_symbol_lock();

}  // namespace mlt::runtime
