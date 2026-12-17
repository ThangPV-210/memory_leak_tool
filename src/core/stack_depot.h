#pragma once

#include <cstddef>
#include <cstdint>

#include "core/raw_allocator.h"

namespace mlt::core {

constexpr std::uint32_t max_stack_depth = 64;
constexpr std::uint32_t invalid_stack_id = 0;

struct StackView {
    const void* const* frames;
    std::uint32_t depth;
};

// Append-only store holding each distinct stack once; not thread-safe.
class StackDepot {
public:
    explicit StackDepot(RawAllocator allocator = malloc_allocator());
    ~StackDepot();
    StackDepot(const StackDepot&) = delete;
    StackDepot& operator=(const StackDepot&) = delete;

    // Returns invalid_stack_id for an empty or too deep stack, or on allocation failure.
    std::uint32_t intern(const void* const* frames, std::uint32_t depth);
    // The view stays valid until the next intern call.
    StackView get(std::uint32_t id) const;
    std::uint32_t size() const { return static_cast<std::uint32_t>(entry_count_); }

private:
    struct Entry {
        std::uint64_t hash;
        std::uint32_t first_frame;
        std::uint32_t depth;
    };

    bool matches(const Entry& entry, std::uint64_t hash, const void* const* frames,
                 std::uint32_t depth) const;
    std::size_t find_bucket(std::uint64_t hash, const void* const* frames,
                            std::uint32_t depth) const;
    bool grow_buckets();

    RawAllocator allocator_;
    Entry* entries_ = nullptr;  // Stack id N lives at entries_[N - 1].
    std::size_t entry_count_ = 0;
    std::size_t entry_capacity_ = 0;
    const void** frames_ = nullptr;
    std::size_t frame_count_ = 0;
    std::size_t frame_capacity_ = 0;
    std::uint32_t* buckets_ = nullptr;  // 0 marks an empty bucket, otherwise a stack id.
    std::size_t bucket_capacity_ = 0;
};

}  // namespace mlt::core
