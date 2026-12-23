#include "core/module_list.h"

#include <intrin.h>

#include <cstring>

namespace mlt::core {

namespace {

struct EntryPosition {
    std::size_t chunk;
    std::size_t offset;
};

EntryPosition position_of(std::size_t index, std::size_t first_chunk_bits) {
    const std::size_t shifted = index + (std::size_t{1} << first_chunk_bits);
    unsigned long top_bit = 0;
    _BitScanReverse64(&top_bit, shifted);
    return {top_bit - first_chunk_bits, shifted - (std::size_t{1} << top_bit)};
}

bool is_same_module(const ModuleIdentity& left, const ModuleIdentity& right) {
    return left.base == right.base && left.size == right.size &&
           left.time_stamp == right.time_stamp &&
           std::memcmp(left.pdb_guid, right.pdb_guid, sizeof(left.pdb_guid)) == 0;
}

}  // namespace

ModuleEntry* ModuleList::add(const ModuleIdentity& identity, std::string_view path) {
    const std::size_t count = entry_count_.load(std::memory_order_relaxed);
    for (std::size_t index = 0; index < count; ++index) {
        ModuleEntry& entry = at(index);
        if (is_same_module(entry.identity, identity) && entry.path == path) {
            entry.is_loaded.store(true, std::memory_order_release);
            return &entry;
        }
    }
    ModuleEntry* const entry = reserve_entry(count);
    if (entry == nullptr) {
        return nullptr;
    }
    auto* const kept_path =
        static_cast<char*>(allocator_.allocate(path.size() + 1, allocator_.context));
    if (kept_path == nullptr) {
        return nullptr;
    }
    std::memcpy(kept_path, path.data(), path.size());
    entry->identity = identity;
    entry->path = {kept_path, path.size()};
    entry->is_loaded.store(true, std::memory_order_relaxed);
    entry_count_.store(count + 1, std::memory_order_release);
    return entry;
}

void ModuleList::mark_unloaded(std::uintptr_t base) {
    ModuleEntry* const entry = find_loaded(base);
    if (entry != nullptr) {
        entry->is_pending.store(false, std::memory_order_relaxed);
        entry->is_loaded.store(false, std::memory_order_release);
    }
}

ModuleEntry* ModuleList::find_loaded(std::uintptr_t address) const {
    const std::size_t count = size();
    for (std::size_t index = 0; index < count; ++index) {
        ModuleEntry& entry = at(index);
        if (address - entry.identity.base < entry.identity.size &&
            entry.is_loaded.load(std::memory_order_acquire)) {
            return &entry;
        }
    }
    return nullptr;
}

ModuleEntry& ModuleList::at(std::size_t index) const {
    const EntryPosition position = position_of(index, first_chunk_bits);
    return chunks_[position.chunk].load(std::memory_order_acquire)[position.offset];
}

ModuleEntry* ModuleList::reserve_entry(std::size_t index) {
    const EntryPosition position = position_of(index, first_chunk_bits);
    if (position.chunk >= chunk_count) {
        return nullptr;
    }
    ModuleEntry* chunk = chunks_[position.chunk].load(std::memory_order_relaxed);
    if (chunk == nullptr) {
        chunk = static_cast<ModuleEntry*>(
            allocate_zeroed(allocator_, std::size_t{1} << (first_chunk_bits + position.chunk),
                            sizeof(ModuleEntry)));
        chunks_[position.chunk].store(chunk, std::memory_order_release);
    }
    return chunk == nullptr ? nullptr : &chunk[position.offset];
}

}  // namespace mlt::core
