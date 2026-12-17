#include "core/stack_depot.h"

#include <cstring>

#include "core/hash.h"

namespace mlt::core {

namespace {

// Ids and frame offsets are stored as 32-bit values.
constexpr std::size_t max_frame_count = UINT32_MAX;
constexpr std::size_t initial_array_capacity = 64;
constexpr std::size_t initial_bucket_capacity = 256;

std::uint64_t hash_frames(const void* const* frames, std::uint32_t depth) {
    std::uint64_t hash = depth;
    for (std::uint32_t index = 0; index < depth; ++index) {
        hash = mix64(hash ^ reinterpret_cast<std::uintptr_t>(frames[index]));
    }
    return hash;
}

template <class Item>
bool reserve_array(const RawAllocator& allocator, Item*& items, std::size_t count,
                   std::size_t& capacity, std::size_t needed) {
    if (needed <= capacity) {
        return true;
    }
    std::size_t new_capacity = capacity == 0 ? initial_array_capacity : capacity;
    while (new_capacity < needed) {
        new_capacity *= 2;
    }
    auto* new_items = static_cast<Item*>(allocate_zeroed(allocator, new_capacity, sizeof(Item)));
    if (new_items == nullptr) {
        return false;
    }
    if (count != 0) {
        std::memcpy(new_items, items, count * sizeof(Item));
    }
    if (items != nullptr) {
        allocator.deallocate(items, allocator.context);
    }
    items = new_items;
    capacity = new_capacity;
    return true;
}

void place_id(std::uint32_t* buckets, std::size_t capacity, std::uint64_t hash, std::uint32_t id) {
    const std::size_t mask = capacity - 1;
    std::size_t index = static_cast<std::size_t>(hash) & mask;
    while (buckets[index] != 0) {
        index = (index + 1) & mask;
    }
    buckets[index] = id;
}

}  // namespace

StackDepot::StackDepot(RawAllocator allocator) : allocator_(allocator) {}

StackDepot::~StackDepot() {
    if (entries_ != nullptr) {
        allocator_.deallocate(entries_, allocator_.context);
    }
    if (frames_ != nullptr) {
        allocator_.deallocate(frames_, allocator_.context);
    }
    if (buckets_ != nullptr) {
        allocator_.deallocate(buckets_, allocator_.context);
    }
}

bool StackDepot::matches(const Entry& entry, std::uint64_t hash, const void* const* frames,
                         std::uint32_t depth) const {
    return entry.hash == hash && entry.depth == depth &&
           std::memcmp(frames_ + entry.first_frame, frames, depth * sizeof(const void*)) == 0;
}

std::size_t StackDepot::find_bucket(std::uint64_t hash, const void* const* frames,
                                    std::uint32_t depth) const {
    const std::size_t mask = bucket_capacity_ - 1;
    std::size_t index = static_cast<std::size_t>(hash) & mask;
    while (buckets_[index] != 0 && !matches(entries_[buckets_[index] - 1], hash, frames, depth)) {
        index = (index + 1) & mask;
    }
    return index;
}

bool StackDepot::grow_buckets() {
    const std::size_t new_capacity =
        bucket_capacity_ == 0 ? initial_bucket_capacity : bucket_capacity_ * 2;
    auto* new_buckets = static_cast<std::uint32_t*>(
        allocate_zeroed(allocator_, new_capacity, sizeof(std::uint32_t)));
    if (new_buckets == nullptr) {
        return false;
    }
    for (std::size_t index = 0; index < entry_count_; ++index) {
        place_id(new_buckets, new_capacity, entries_[index].hash,
                 static_cast<std::uint32_t>(index + 1));
    }
    if (buckets_ != nullptr) {
        allocator_.deallocate(buckets_, allocator_.context);
    }
    buckets_ = new_buckets;
    bucket_capacity_ = new_capacity;
    return true;
}

std::uint32_t StackDepot::intern(const void* const* frames, std::uint32_t depth) {
    if (frames == nullptr || depth == 0 || depth > max_stack_depth) {
        return invalid_stack_id;
    }
    const std::uint64_t hash = hash_frames(frames, depth);
    if (bucket_capacity_ != 0) {
        const std::uint32_t existing_id = buckets_[find_bucket(hash, frames, depth)];
        if (existing_id != 0) {
            return existing_id;
        }
    }
    if (entry_count_ + 1 >= max_frame_count || frame_count_ + depth > max_frame_count) {
        return invalid_stack_id;
    }
    // Keep bucket load factor at or below 0.5.
    if ((entry_count_ + 1) * 2 > bucket_capacity_ && !grow_buckets()) {
        return invalid_stack_id;
    }
    if (!reserve_array(allocator_, entries_, entry_count_, entry_capacity_, entry_count_ + 1) ||
        !reserve_array(allocator_, frames_, frame_count_, frame_capacity_, frame_count_ + depth)) {
        return invalid_stack_id;
    }
    std::memcpy(frames_ + frame_count_, frames, depth * sizeof(const void*));
    entries_[entry_count_] = {hash, static_cast<std::uint32_t>(frame_count_), depth};
    frame_count_ += depth;
    const auto id = static_cast<std::uint32_t>(++entry_count_);
    place_id(buckets_, bucket_capacity_, hash, id);
    return id;
}

StackView StackDepot::get(std::uint32_t id) const {
    if (id == invalid_stack_id || id > entry_count_) {
        return {nullptr, 0};
    }
    const Entry& entry = entries_[id - 1];
    return {frames_ + entry.first_frame, entry.depth};
}

}  // namespace mlt::core
