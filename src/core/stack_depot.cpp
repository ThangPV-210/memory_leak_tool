#include "core/stack_depot.h"

#include <intrin.h>

#include <cstring>

#include "core/hash.h"

namespace mlt::core {

namespace {

constexpr std::size_t initial_frame_chunk = 1024;
constexpr std::size_t initial_bucket_capacity = 256;

constexpr std::size_t steps_per_frame_slot = sizeof(const void*) / sizeof(std::uint16_t);

static_assert(initial_frame_chunk >= max_stack_depth * 2);

// Two independent lanes let the CPU run the multiplies in parallel; mix64 spreads the result.
std::uint64_t hash_frames(const void* const* frames, std::uint32_t depth) {
    constexpr std::uint64_t multiplier = 0x9e3779b97f4a7c15ULL;
    const auto add_frame = [](std::uint64_t lane, const void* frame) {
        return _rotl64((lane ^ reinterpret_cast<std::uintptr_t>(frame)) * multiplier, 29);
    };
    std::uint64_t even_lane = depth;
    std::uint64_t odd_lane = multiplier;
    std::uint32_t index = 0;
    for (; index + 1 < depth; index += 2) {
        even_lane = add_frame(even_lane, frames[index]);
        odd_lane = add_frame(odd_lane, frames[index + 1]);
    }
    if (index < depth) {
        even_lane = add_frame(even_lane, frames[index]);
    }
    return mix64(even_lane ^ _rotl64(odd_lane, 32));
}

bool is_valid_stack(const void* const* frames, std::uint32_t depth) {
    return frames != nullptr && depth != 0 && depth <= max_stack_depth;
}

// Release pairs with the acquire in find_hashed, which then sees the whole entry.
void place_id(std::atomic<std::uint32_t>* ids, std::size_t capacity, std::uint64_t hash,
              std::uint32_t id) {
    const std::size_t mask = capacity - 1;
    std::size_t index = static_cast<std::size_t>(hash) & mask;
    while (ids[index].load(std::memory_order_relaxed) != 0) {
        index = (index + 1) & mask;
    }
    ids[index].store(id, std::memory_order_release);
}

}  // namespace

StackDepot::StackDepot(RawAllocator allocator) : allocator_(allocator) {}

StackDepot::~StackDepot() {
    while (owned_blocks_ != nullptr) {
        OwnedBlock* next = owned_blocks_->next;
        allocator_.deallocate(owned_blocks_, allocator_.context);
        owned_blocks_ = next;
    }
}

template <class Item>
Item* StackDepot::allocate_items(std::size_t count) {
    static_assert(alignof(Item) <= alignof(OwnedBlock));
    if (count > (SIZE_MAX - sizeof(OwnedBlock)) / sizeof(Item)) {
        return nullptr;
    }
    auto* block = static_cast<OwnedBlock*>(
        allocate_zeroed(allocator_, 1, sizeof(OwnedBlock) + count * sizeof(Item)));
    if (block == nullptr) {
        return nullptr;
    }
    block->next = owned_blocks_;
    owned_blocks_ = block;
    return reinterpret_cast<Item*>(block + 1);
}

StackDepot::EntryPosition StackDepot::position_of(std::uint32_t id) {
    const std::uint64_t shifted = std::uint64_t{id} - 1 + (std::uint64_t{1} << first_chunk_bits);
    unsigned long highest_bit = 0;
    _BitScanReverse64(&highest_bit, shifted);
    return {highest_bit - first_chunk_bits,
            static_cast<std::size_t>(shifted - (std::uint64_t{1} << highest_bit))};
}

const StackDepot::Entry& StackDepot::entry_of(std::uint32_t id) const {
    const EntryPosition position = position_of(id);
    return entry_chunks_[position.chunk].load(std::memory_order_acquire)[position.offset];
}

std::uint32_t StackDepot::find_hashed(std::uint64_t hash, const void* const* frames,
                                      std::uint32_t depth) const {
    const BucketTable* table = buckets_.load(std::memory_order_acquire);
    if (table == nullptr) {
        return invalid_stack_id;
    }
    const std::size_t mask = table->capacity - 1;
    for (std::size_t index = static_cast<std::size_t>(hash) & mask;; index = (index + 1) & mask) {
        const std::uint32_t id = table->ids[index].load(std::memory_order_acquire);
        if (id == 0) {
            return invalid_stack_id;
        }
        const Entry& entry = entry_of(id);
        if (entry.hash == hash && entry.depth == depth &&
            std::memcmp(entry.frames, frames, depth * sizeof(const void*)) == 0) {
            return id;
        }
    }
}

std::uint32_t StackDepot::find(const void* const* frames, std::uint32_t depth) const {
    if (!is_valid_stack(frames, depth)) {
        return invalid_stack_id;
    }
    return find_hashed(hash_frames(frames, depth), frames, depth);
}

bool StackDepot::grow_buckets() {
    const BucketTable* old_table = buckets_.load(std::memory_order_relaxed);
    const std::size_t new_capacity =
        old_table == nullptr ? initial_bucket_capacity : old_table->capacity * 2;
    auto* new_table = allocate_items<BucketTable>(1);
    if (new_table == nullptr) {
        return false;
    }
    new_table->ids = allocate_items<std::atomic<std::uint32_t>>(new_capacity);
    if (new_table->ids == nullptr) {
        return false;
    }
    new_table->capacity = new_capacity;
    const std::uint32_t count = entry_count_.load(std::memory_order_relaxed);
    for (std::uint32_t id = 1; id <= count; ++id) {
        place_id(new_table->ids, new_capacity, entry_of(id).hash, id);
    }
    buckets_.store(new_table, std::memory_order_release);
    return true;
}

const void** StackDepot::reserve_frames(std::size_t count) {
    if (free_frame_count_ < count) {
        const std::size_t chunk_size =
            next_frame_chunk_ == 0 ? initial_frame_chunk : next_frame_chunk_;
        const void** chunk = allocate_items<const void*>(chunk_size);
        if (chunk == nullptr) {
            return nullptr;
        }
        free_frames_ = chunk;
        free_frame_count_ = chunk_size;
        next_frame_chunk_ = chunk_size * 2;
    }
    return free_frames_;
}

std::uint32_t StackDepot::intern(const void* const* frames, std::uint32_t depth,
                                 const std::uint16_t* steps) {
    if (!is_valid_stack(frames, depth)) {
        return invalid_stack_id;
    }
    const std::uint64_t hash = hash_frames(frames, depth);
    const std::uint32_t existing_id = find_hashed(hash, frames, depth);
    if (existing_id != invalid_stack_id) {
        return existing_id;
    }
    const std::uint32_t count = entry_count_.load(std::memory_order_relaxed);
    const std::uint32_t id = count + 1;
    const EntryPosition position = position_of(id);
    if (position.chunk >= entry_chunk_count) {
        return invalid_stack_id;
    }
    // Keep bucket load factor at or below 0.5.
    const BucketTable* table = buckets_.load(std::memory_order_relaxed);
    if ((table == nullptr || std::size_t{id} * 2 > table->capacity) && !grow_buckets()) {
        return invalid_stack_id;
    }
    std::atomic<Entry*>& chunk = entry_chunks_[position.chunk];
    if (chunk.load(std::memory_order_relaxed) == nullptr) {
        auto* entries =
            allocate_items<Entry>(std::size_t{1} << (first_chunk_bits + position.chunk));
        if (entries == nullptr) {
            return invalid_stack_id;
        }
        chunk.store(entries, std::memory_order_release);
    }
    const std::size_t step_slot_count =
        steps == nullptr ? 0 : (depth + steps_per_frame_slot - 1) / steps_per_frame_slot;
    const void** stored_frames = reserve_frames(depth + step_slot_count);
    if (stored_frames == nullptr) {
        return invalid_stack_id;
    }
    std::memcpy(stored_frames, frames, depth * sizeof(const void*));
    if (steps != nullptr) {
        std::memcpy(stored_frames + depth, steps, depth * sizeof(std::uint16_t));
    }
    free_frames_ += depth + step_slot_count;
    free_frame_count_ -= depth + step_slot_count;
    chunk.load(std::memory_order_relaxed)[position.offset] = {hash, stored_frames, depth,
                                                              steps != nullptr};
    entry_count_.store(id, std::memory_order_release);
    table = buckets_.load(std::memory_order_relaxed);
    place_id(table->ids, table->capacity, hash, id);
    return id;
}

StackView StackDepot::get(std::uint32_t id) const {
    if (id == invalid_stack_id || id > size()) {
        return {nullptr, 0};
    }
    const Entry& entry = entry_of(id);
    const auto* const steps = reinterpret_cast<const std::uint16_t*>(entry.frames + entry.depth);
    return {entry.frames, entry.depth, entry.has_steps ? steps : nullptr};
}

}  // namespace mlt::core
