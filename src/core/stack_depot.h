#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/raw_allocator.h"

namespace mlt::core {

constexpr std::uint32_t max_stack_depth = 64;
constexpr std::uint32_t invalid_stack_id = 0;

struct StackView {
    const void* const* frames;
    std::uint32_t depth;
    // For each frame how many stack slots away the next one was, or null when that was not given.
    const std::uint16_t* steps = nullptr;
};

// Append-only store holding each distinct stack once.
// Calls to intern need a lock; find, get and size may run alongside them without one.
class StackDepot {
public:
    explicit StackDepot(RawAllocator allocator = malloc_allocator());
    ~StackDepot();
    StackDepot(const StackDepot&) = delete;
    StackDepot& operator=(const StackDepot&) = delete;

    // Returns invalid_stack_id for an empty or too deep stack, or on allocation failure.
    // Steps, one per frame, are only kept with a new stack; a known one keeps its own.
    std::uint32_t intern(const void* const* frames, std::uint32_t depth,
                         const std::uint16_t* steps = nullptr);
    // Returns invalid_stack_id when the stack is unknown or was interned a moment ago.
    std::uint32_t find(const void* const* frames, std::uint32_t depth) const;
    // The view stays valid as long as the depot.
    StackView get(std::uint32_t id) const;
    std::uint32_t size() const { return entry_count_.load(std::memory_order_acquire); }

private:
    // Heads every allocation; nothing is freed early, so lock-free readers never dangle.
    struct OwnedBlock {
        OwnedBlock* next;
    };
    struct Entry {
        std::uint64_t hash;
        const void* const* frames;  // The steps follow the frames, if there are any.
        std::uint32_t depth;
        bool has_steps;
    };
    struct BucketTable {
        std::atomic<std::uint32_t>* ids;  // 0 marks an empty bucket, otherwise a stack id.
        std::size_t capacity;
    };

    // Chunk N holds first_chunk_entries << N entries, which covers every 32-bit id.
    static constexpr std::size_t first_chunk_bits = 6;
    static constexpr std::size_t entry_chunk_count = 32 - first_chunk_bits;

    struct EntryPosition {
        std::size_t chunk;
        std::size_t offset;
    };

    static EntryPosition position_of(std::uint32_t id);

    template <class Item>
    Item* allocate_items(std::size_t count);
    const Entry& entry_of(std::uint32_t id) const;
    std::uint32_t find_hashed(std::uint64_t hash, const void* const* frames,
                              std::uint32_t depth) const;
    bool grow_buckets();
    const void** reserve_frames(std::size_t count);

    RawAllocator allocator_;
    OwnedBlock* owned_blocks_ = nullptr;
    std::atomic<Entry*> entry_chunks_[entry_chunk_count]{};
    std::atomic<std::uint32_t> entry_count_{0};
    std::atomic<const BucketTable*> buckets_{nullptr};
    const void** free_frames_ = nullptr;
    std::size_t free_frame_count_ = 0;
    std::size_t next_frame_chunk_ = 0;
};

}  // namespace mlt::core
