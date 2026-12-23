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

inline std::uintptr_t address_of(const void* frame) {
    return reinterpret_cast<std::uintptr_t>(frame) & ((std::uintptr_t{1} << generation_shift) - 1);
}

inline std::uint32_t generation_of(const void* frame) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(frame) >> generation_shift);
}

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
    std::atomic<bool> has_static_crt;
    // Its CRT has not run the global destructors yet.
    std::atomic<bool> is_pending;
    // Loaded while the program ran, not at its start.
    std::atomic<bool> is_late;
    std::atomic<bool> is_system;
    std::atomic<bool> has_loaded_symbols;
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
    void init(RawAllocator allocator) { allocator_ = allocator; }

    // Returns the existing entry when the same DLL is back at the same address.
    // Returns nullptr on allocation failure.
    ModuleEntry* add(const ModuleIdentity& identity, std::string_view path);
    void mark_unloaded(std::uintptr_t base);

    // The loaded module that contains the address, or nullptr.
    ModuleEntry* find_loaded(std::uintptr_t address) const;
    // Marks the frame when its module took over addresses of an earlier one.
    const void* tag_frame(const void* frame) const;
    // The module a tagged frame comes from, loaded or not, or nullptr.
    ModuleEntry* find_module(const void* frame) const;
    bool has_replaced_modules() const {
        return generation_count_.load(std::memory_order_relaxed) != 0;
    }
    // Grows each time a module loads over addresses that another one had.
    std::size_t swap_count() const { return swap_count_.load(std::memory_order_acquire); }
    std::size_t size() const { return entry_count_.load(std::memory_order_acquire); }
    ModuleEntry& at(std::size_t index) const;

private:
    // Chunk N holds first_chunk_entries << N entries.
    static constexpr std::size_t first_chunk_bits = 6;
    static constexpr std::size_t chunk_count = 32 - first_chunk_bits;

    ModuleEntry* reserve_entry(std::size_t index);
    void activate(ModuleEntry& entry);
    bool mark_shared_addresses(ModuleEntry& entry, std::size_t count);

    RawAllocator allocator_{};
    std::atomic<ModuleEntry*> chunks_[chunk_count]{};
    std::atomic<std::size_t> entry_count_{0};
    std::atomic<std::uint32_t> generation_count_{0};
    std::atomic<std::size_t> swap_count_{0};
};

}  // namespace mlt::core
