#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/raw_allocator.h"

namespace mlt::core {

struct ModuleEntry {
    std::uintptr_t base;
    std::uintptr_t size;
    // UTF-8, and a copy, as the module may be unloaded.
    std::string_view path;
    std::atomic<bool> is_exe;
    std::atomic<bool> is_hooked;
    // Its CRT has not run the global destructors yet.
    std::atomic<bool> is_pending;
    // A user module that links the CRT statically (/MT, /MTd); its malloc and new go through its
    // HeapAlloc, which is hooked when is_hooked is set.
    std::atomic<bool> has_static_crt;
    // Static CRT only. It detaches after mlt.dll, so its global destructors run after the exit
    // report.
    std::atomic<bool> outlives_mlt;
    // Static CRT only. One of its blocks has the header of the debug heap.
    std::atomic<bool> has_debug_heap;
    // Set by a report with symbols, for a later one that must not call DbgHelp.
    std::atomic<bool> has_pdb;
};

// Append-only list without a fixed size. One thread at a time may add; the others may read
// meanwhile without a lock, and an entry never moves.
class ModuleList {
public:
    // Zeroed memory is a valid empty list.
    void init(RawAllocator allocator) { allocator_ = allocator; }

    // Returns nullptr on allocation failure.
    ModuleEntry* add(std::uintptr_t base, std::uintptr_t size, std::string_view path);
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
