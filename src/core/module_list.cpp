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

void set_flags(ModuleEntry& entry, const ModuleFlags& flags) {
    entry.is_exe = flags.is_exe;
    entry.is_system = flags.is_system;
    entry.is_late = flags.is_late;
}

}  // namespace

bool ModuleList::reserve(std::size_t count) {
    for (std::size_t index = 0; index < count; ++index) {
        if (reserve_entry(index) == nullptr) {
            return false;
        }
    }
    return true;
}

ModuleEntry* ModuleList::add(const ModuleIdentity& identity, std::string_view path,
                             const ModuleFlags& flags) {
    const std::size_t count = entry_count_.load(std::memory_order_relaxed);
    ModuleEntry* added = nullptr;
    for (std::size_t index = 0; index < count && added == nullptr; ++index) {
        ModuleEntry& entry = at(index);
        if (is_same_module(entry.identity, identity) && entry.path == path) {
            added = &entry;
            set_flags(entry, flags);
        }
    }
    if (added == nullptr && (!flags.is_late || count < limit_)) {
        added = append(identity, path, flags);
    }
    if (added != nullptr) {
        activate(*added);
    } else {
        // DbgHelp may take its symbols for those of an earlier module at these addresses.
        mark_shared_addresses(identity);
        dropped_count_.fetch_add(1, std::memory_order_release);
        needs_tags_.store(true, std::memory_order_release);
    }
    forget_regions();
    return added;
}

ModuleEntry* ModuleList::append(const ModuleIdentity& identity, std::string_view path,
                                const ModuleFlags& flags) {
    const std::size_t count = entry_count_.load(std::memory_order_relaxed);
    ModuleEntry* const entry = reserve_entry(count);
    if (entry == nullptr) {
        return nullptr;
    }
    auto* const kept_path =
        static_cast<char*>(allocator_.allocate(path.size() + 1, allocator_.context));
    entry->path = unknown_module;
    if (kept_path != nullptr) {
        std::memcpy(kept_path, path.data(), path.size());
        entry->path = {kept_path, path.size()};
    }
    entry->identity = identity;
    set_flags(*entry, flags);
    entry->shares_addresses = mark_shared_addresses(identity);
    if (entry->shares_addresses) {
        entry->generation = ++generation_count_;
        needs_tags_.store(true, std::memory_order_release);
    }
    entry_count_.store(count + 1, std::memory_order_release);
    return entry;
}

void ModuleList::mark_unloaded(std::uintptr_t base) {
    ModuleEntry* const entry = find_loaded(base);
    if (entry != nullptr) {
        entry->is_pending.store(false, std::memory_order_relaxed);
        entry->is_loaded.store(false, std::memory_order_release);
    }
    forget_regions();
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
    const std::uint64_t region = address >> region_shift;
    std::atomic<std::uint64_t>& slot = regions_[region % region_slot_count];
    const std::uint64_t known = slot.load(std::memory_order_relaxed);
    if (known >> 16 == region) {
        return make_frame(address, static_cast<std::uint32_t>(known & 0xffff));
    }
    const ModuleEntry* const entry = find_loaded(address);
    const std::uint32_t generation = entry == nullptr ? unknown_generation : entry->generation;
    // Never late for code that runs. A wrong address, from a walk that lost its way, can be; the
    // frames of the next module there then lose their name until a DLL loads or unloads.
    slot.store(region << 16 | generation, std::memory_order_relaxed);
    return make_frame(address, generation);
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

bool ModuleList::mark_shared_addresses(const ModuleIdentity& added) {
    const std::size_t count = entry_count_.load(std::memory_order_relaxed);
    bool is_shared = false;
    for (std::size_t index = 0; index < count; ++index) {
        ModuleEntry& earlier = at(index);
        const ModuleIdentity& other = earlier.identity;
        if (added.base < other.base + other.size && other.base < added.base + added.size) {
            earlier.shares_addresses = true;
            is_shared = true;
        }
    }
    return is_shared;
}

void ModuleList::forget_regions() {
    for (std::atomic<std::uint64_t>& region : regions_) {
        region.store(0, std::memory_order_relaxed);
    }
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
