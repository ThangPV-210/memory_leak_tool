#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/raw_allocator.h"

namespace mlt::core {

// Tells two builds of a DLL apart: they may share the path, the base and even the time stamp.
struct ModuleIdentity {
    std::uintptr_t base;
    std::size_t size;
    std::uint32_t time_stamp;
    // Zero without debug info.
    unsigned char pdb_guid[16];
};

// A frame of a stack keeps the generation of its module in the bits above every user address.
constexpr unsigned generation_shift = 48;
constexpr std::uint32_t unknown_generation = 0xffff;
// How many modules the list holds before it takes no more late ones. Each needs at most one
// generation, so those never run out.
constexpr std::size_t max_listed_modules = 16384;
static_assert(max_listed_modules < unknown_generation);

inline std::uintptr_t address_of(const void* frame) {
    return reinterpret_cast<std::uintptr_t>(frame) & ((std::uintptr_t{1} << generation_shift) - 1);
}

inline std::uint32_t generation_of(const void* frame) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(frame) >> generation_shift);
}

// The frame with this address in the module of that generation.
inline const void* make_frame(std::uintptr_t address, std::uint32_t generation) {
    return reinterpret_cast<const void*>(
        address | (static_cast<std::uintptr_t>(generation) << generation_shift));
}

constexpr std::string_view unknown_module = "<unknown module>";

// What is known about a module before it is patched; see ModuleEntry.
struct ModuleFlags {
    bool is_exe = false;
    bool is_system = false;
    bool is_late = false;
};

struct ModuleEntry {
    ModuleIdentity identity;
    // UTF-8; lives as long as the entry.
    std::string_view path;
    // 0 unless an earlier module had some of the addresses.
    std::uint32_t generation;
    // Some other entry has some of the addresses.
    std::atomic<bool> shares_addresses;
    std::atomic<bool> is_loaded;
    std::atomic<bool> is_hooked;
    // A user module that links the CRT statically (/MT, /MTd); its malloc and new go through its
    // HeapAlloc, which is hooked when is_hooked is set.
    std::atomic<bool> has_static_crt;
    // Its CRT has not run the global destructors yet.
    std::atomic<bool> is_pending;
    // Loaded while the program ran, not at its start.
    std::atomic<bool> is_late;
    std::atomic<bool> is_system;
    std::atomic<bool> has_loaded_symbols;
    std::atomic<bool> is_exe;
    // Static CRT only. It detaches after mlt.dll, so its global destructors run after the exit
    // report.
    std::atomic<bool> outlives_mlt;
    // Static CRT only. One of its blocks has the header of the debug heap.
    std::atomic<bool> has_debug_heap;
    // Set by a report with symbols, for a later one that must not call DbgHelp.
    std::atomic<bool> has_pdb;
    // DbgHelp did not know the module at the last lookup.
    std::atomic<bool> lookup_skipped;
    // Loaded while the program ran, and it links the CRT statically: mlt sees only its frees.
    std::atomic<bool> is_untracked;
    // Links the modules with a static CRT.
    ModuleEntry* next_static;
};

// The part of a path after its last separator.
inline std::string_view file_name_of(std::string_view path) {
    const std::size_t separator = path.find_last_of("\\/");
    return separator == std::string_view::npos ? path : path.substr(separator + 1);
}

// Append-only list of every module the process has had, so a report can name an unloaded one.
// Calls to add and mark_unloaded need a lock; the others may run alongside them without one.
class ModuleList {
public:
    // Zeroed memory is a valid empty list.
    void init(RawAllocator allocator, std::size_t limit = max_listed_modules) {
        allocator_ = allocator;
        limit_ = limit;
    }

    // Makes room for that many modules in all, so adding them cannot fail.
    bool reserve(std::size_t count);
    // Returns the existing entry, with the new flags, when the same DLL is back at the same
    // address. Returns nullptr without room, or for a late module when the list is full. A path
    // that cannot be copied becomes unknown_module.
    ModuleEntry* add(const ModuleIdentity& identity, std::string_view path,
                     const ModuleFlags& flags);
    void mark_unloaded(std::uintptr_t base);

    // The loaded module that contains the address, or nullptr.
    ModuleEntry* find_loaded(std::uintptr_t address) const;
    // Marks the frame when its module took over addresses of an earlier one or is not listed.
    // The module must stay loaded meanwhile, as it does while a thread runs in it.
    const void* tag_frame(const void* frame) const;
    // The module a tagged frame comes from, loaded or not, or nullptr.
    ModuleEntry* find_module(const void* frame) const;
    bool needs_tags() const { return needs_tags_.load(std::memory_order_relaxed); }
    // Grows each time a module loads over addresses that another one had.
    std::size_t swap_count() const { return swap_count_.load(std::memory_order_acquire); }
    // How often a module could not be listed.
    std::size_t dropped_count() const { return dropped_count_.load(std::memory_order_acquire); }
    std::size_t limit() const { return limit_; }
    std::size_t size() const { return entry_count_.load(std::memory_order_acquire); }
    ModuleEntry& at(std::size_t index) const;

private:
    // Chunk N holds first_chunk_entries << N entries.
    static constexpr std::size_t first_chunk_bits = 6;
    static constexpr std::size_t chunk_count = 32 - first_chunk_bits;
    // Windows gives each module whole regions of this size.
    static constexpr unsigned region_shift = 16;
    static constexpr std::size_t region_slot_count = 1024;

    ModuleEntry* append(const ModuleIdentity& identity, std::string_view path,
                        const ModuleFlags& flags);
    ModuleEntry* reserve_entry(std::size_t index);
    void activate(ModuleEntry& entry);
    // True when a listed module has or had some of the addresses.
    bool mark_shared_addresses(const ModuleIdentity& added);
    void forget_regions();

    RawAllocator allocator_{};
    std::size_t limit_ = 0;
    std::atomic<bool> needs_tags_{false};
    std::atomic<std::size_t> dropped_count_{0};
    // Which generation a region has, for tag_frame: the region number above, the generation below.
    mutable std::atomic<std::uint64_t> regions_[region_slot_count]{};
    std::atomic<ModuleEntry*> chunks_[chunk_count]{};
    std::atomic<std::size_t> entry_count_{0};
    std::atomic<std::uint32_t> generation_count_{0};
    std::atomic<std::size_t> swap_count_{0};
};

}  // namespace mlt::core
