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

struct ModuleEntry {
    ModuleIdentity identity;
    // UTF-8; lives as long as the entry.
    std::string_view path;
    std::atomic<bool> is_loaded;
    std::atomic<bool> is_hooked;
    std::atomic<bool> has_static_crt;
    // Its CRT has not run the global destructors yet.
    std::atomic<bool> is_pending;
};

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
    std::size_t size() const { return entry_count_.load(std::memory_order_acquire); }
    ModuleEntry& at(std::size_t index) const;

private:
    // Chunk N holds first_chunk_entries << N entries.
    static constexpr std::size_t first_chunk_bits = 6;
    static constexpr std::size_t chunk_count = 32 - first_chunk_bits;

    ModuleEntry* reserve_entry(std::size_t index);

    RawAllocator allocator_{};
    std::atomic<ModuleEntry*> chunks_[chunk_count]{};
    std::atomic<std::size_t> entry_count_{0};
};

}  // namespace mlt::core
