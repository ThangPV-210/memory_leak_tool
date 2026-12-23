#include "core/module_list.h"

#include <intrin.h>

#include <algorithm>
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
            activate(entry);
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
    if (mark_shared_addresses(*entry, count)) {
        // Past the last number the frames of such modules only show their addresses.
        entry->generation =
            std::min(generation_count_.load(std::memory_order_relaxed) + 1, unknown_generation);
        generation_count_.store(entry->generation, std::memory_order_release);
    }
    activate(*entry);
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

const void* ModuleList::tag_frame(const void* frame) const {
    const auto address = reinterpret_cast<std::uintptr_t>(frame);
    const ModuleEntry* const entry = find_loaded(address);
    if (entry == nullptr || entry->generation == 0) {
        return frame;
    }
    return reinterpret_cast<const void*>(
        address | (static_cast<std::uintptr_t>(entry->generation) << generation_shift));
}

ModuleEntry* ModuleList::find_module(const void* frame) const {
    const std::uint32_t generation = generation_of(frame);
    if (generation == unknown_generation) {
        return nullptr;
    }
    const std::uintptr_t address = address_of(frame);
    const std::size_t count = size();
    for (std::size_t index = 0; index < count; ++index) {
        ModuleEntry& entry = at(index);
        if (entry.generation == generation && address - entry.identity.base < entry.identity.size) {
            return &entry;
        }
    }
    return nullptr;
}

void ModuleList::activate(ModuleEntry& entry) {
    entry.is_loaded.store(true, std::memory_order_release);
    if (entry.shares_addresses) {
        swap_count_.fetch_add(1, std::memory_order_release);
    }
}

bool ModuleList::mark_shared_addresses(ModuleEntry& entry, std::size_t count) {
    const ModuleIdentity& added = entry.identity;
    bool is_shared = false;
    for (std::size_t index = 0; index < count; ++index) {
        ModuleEntry& earlier = at(index);
        const ModuleIdentity& other = earlier.identity;
        if (added.base < other.base + other.size && other.base < added.base + added.size) {
            earlier.shares_addresses = true;
            is_shared = true;
        }
    }
    entry.shares_addresses = is_shared;
    return is_shared;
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
