#include "core/aggregator.h"

#include <algorithm>

namespace mlt::core {

Aggregator::Aggregator(RawAllocator allocator) : allocator_(allocator) {}

Aggregator::~Aggregator() { release(); }

void Aggregator::release() {
    if (group_of_stack_ != nullptr) {
        allocator_.deallocate(group_of_stack_, allocator_.context);
        group_of_stack_ = nullptr;
    }
    if (groups_ != nullptr) {
        allocator_.deallocate(groups_, allocator_.context);
        groups_ = nullptr;
    }
    stack_slot_count_ = 0;
    group_count_ = 0;
    total_blocks_ = 0;
    total_bytes_ = 0;
}

bool Aggregator::reset(std::uint32_t stack_count) {
    release();
    const std::size_t slot_count = std::size_t{stack_count} + 1;
    group_of_stack_ =
        static_cast<std::uint32_t*>(allocate_zeroed(allocator_, slot_count, sizeof(std::uint32_t)));
    groups_ = static_cast<LeakGroup*>(allocate_zeroed(allocator_, slot_count, sizeof(LeakGroup)));
    if (group_of_stack_ == nullptr || groups_ == nullptr) {
        release();
        return false;
    }
    stack_slot_count_ = slot_count;
    return true;
}

// Returns the group of the stack, adding the empty one when there is none.
LeakGroup& Aggregator::open_group(const LeakGroup& empty) {
    std::uint32_t& group_slot = group_of_stack_[empty.stack_id];
    if (group_slot == 0) {
        groups_[group_count_] = empty;
        group_slot = static_cast<std::uint32_t>(++group_count_);
    }
    return groups_[group_slot - 1];
}

bool Aggregator::add(const void* ptr, const AllocRecord& record) {
    if (record.stack_id >= stack_slot_count_) {
        return false;
    }
    LeakGroup& group =
        open_group({record.stack_id, 0, 0, record.size, record.size, ptr, record.seq});
    ++group.blocks;
    group.bytes += record.size;
    group.min_size = std::min(group.min_size, record.size);
    group.max_size = std::max(group.max_size, record.size);
    if (record.seq < group.sample_seq) {
        group.sample = ptr;
        group.sample_seq = record.seq;
    }
    ++total_blocks_;
    total_bytes_ += record.size;
    return true;
}

void Aggregator::move_group(std::size_t index, Aggregator& target) {
    const LeakGroup moved = groups_[index];
    LeakGroup& group = target.open_group(
        {moved.stack_id, 0, 0, moved.min_size, moved.max_size, moved.sample, moved.sample_seq});
    group.blocks += moved.blocks;
    group.bytes += moved.bytes;
    group.min_size = std::min(group.min_size, moved.min_size);
    group.max_size = std::max(group.max_size, moved.max_size);
    if (moved.sample_seq < group.sample_seq) {
        group.sample = moved.sample;
        group.sample_seq = moved.sample_seq;
    }
    target.total_blocks_ += moved.blocks;
    target.total_bytes_ += moved.bytes;
    total_blocks_ -= moved.blocks;
    total_bytes_ -= moved.bytes;
    group_of_stack_[moved.stack_id] = 0;
    --group_count_;
    if (index != group_count_) {
        groups_[index] = groups_[group_count_];
        group_of_stack_[groups_[index].stack_id] = static_cast<std::uint32_t>(index + 1);
    }
}

std::size_t Aggregator::count_at_least(std::uint64_t min_bytes) const {
    return static_cast<std::size_t>(
        std::count_if(groups_, groups_ + group_count_,
                      [min_bytes](const LeakGroup& group) { return group.bytes >= min_bytes; }));
}

void Aggregator::sort_by_bytes() {
    std::sort(groups_, groups_ + group_count_, [](const LeakGroup& lhs, const LeakGroup& rhs) {
        if (lhs.bytes != rhs.bytes) {
            return lhs.bytes > rhs.bytes;
        }
        if (lhs.blocks != rhs.blocks) {
            return lhs.blocks > rhs.blocks;
        }
        return lhs.stack_id < rhs.stack_id;
    });
    // Rebuild the lookup so later add calls find the moved groups.
    for (std::size_t index = 0; index < group_count_; ++index) {
        group_of_stack_[groups_[index].stack_id] = static_cast<std::uint32_t>(index + 1);
    }
}

}  // namespace mlt::core
