#pragma once

#include <cstddef>
#include <cstdint>

#include "core/ptr_table.h"
#include "core/raw_allocator.h"

namespace mlt::core {

struct LeakGroup {
    std::uint32_t stack_id;
    std::uint64_t blocks;
    std::uint64_t bytes;
    std::size_t min_size;
    std::size_t max_size;
    const void* sample;  // Oldest block of the group, for the data dump.
    std::uint64_t sample_seq;
};

// Groups live blocks by stack id for the leak report; not thread-safe.
class Aggregator {
public:
    explicit Aggregator(RawAllocator allocator = malloc_allocator());
    ~Aggregator();
    Aggregator(const Aggregator&) = delete;
    Aggregator& operator=(const Aggregator&) = delete;

    // Accepts stack ids in [0, stack_count] and drops earlier groups.
    bool reset(std::uint32_t stack_count);
    // Returns false when the stack id is out of range.
    bool add(const void* ptr, const AllocRecord& record);
    // Moves a group to the target, which has the same stack_count; the last group takes its index.
    void move_group(std::size_t index, Aggregator& target);
    // Largest bytes first, then most blocks, then lowest stack id.
    void sort_by_bytes();

    std::size_t group_count() const { return group_count_; }
    const LeakGroup& group(std::size_t index) const { return groups_[index]; }
    // Counts the groups that min_bytes keeps; after sort_by_bytes they come first.
    std::size_t count_at_least(std::uint64_t min_bytes) const;
    std::uint64_t total_blocks() const { return total_blocks_; }
    std::uint64_t total_bytes() const { return total_bytes_; }

private:
    LeakGroup& open_group(const LeakGroup& empty);
    void release();

    RawAllocator allocator_;
    std::uint32_t* group_of_stack_ = nullptr;  // Group index + 1; 0 means no group yet.
    LeakGroup* groups_ = nullptr;
    std::size_t stack_slot_count_ = 0;
    std::size_t group_count_ = 0;
    std::uint64_t total_blocks_ = 0;
    std::uint64_t total_bytes_ = 0;
};

}  // namespace mlt::core
