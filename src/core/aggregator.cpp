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

bool Aggregator::add(const void* ptr, const AllocRecord& record) {
    if (record.stack_id >= stack_slot_count_) {
        return false;
    }
    std::uint32_t& group_slot = group_of_stack_[record.stack_id];
    if (group_slot == 0) {
        groups_[group_count_] = {record.stack_id, 0, 0, record.size, record.size, ptr, record.seq};
        group_slot = static_cast<std::uint32_t>(++group_count_);
    }
    LeakGroup& group = groups_[group_slot - 1];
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
