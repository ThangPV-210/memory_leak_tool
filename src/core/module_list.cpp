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

}  // namespace

ModuleEntry* ModuleList::add(std::uintptr_t base, std::uintptr_t size, std::string_view path) {
    const std::size_t index = entry_count_.load(std::memory_order_relaxed);
    ModuleEntry* const entry = reserve_entry(index);
    if (entry == nullptr) {
        return nullptr;
    }
    auto* const kept_path =
        static_cast<char*>(allocator_.allocate(path.size() + 1, allocator_.context));
    if (kept_path == nullptr) {
        return nullptr;
    }
    std::memcpy(kept_path, path.data(), path.size());
    entry->base = base;
    entry->size = size;
    entry->path = {kept_path, path.size()};
    entry_count_.store(index + 1, std::memory_order_release);
    return entry;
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
