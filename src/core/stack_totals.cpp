#include "core/stack_totals.h"

namespace mlt::core {

namespace {

constexpr std::uint64_t spare_stacks = 1024;

}  // namespace

StackTotals::~StackTotals() {
    if (totals_ != nullptr) {
        allocator_.deallocate(totals_, allocator_.context);
    }
}

bool StackTotals::start(std::uint32_t stack_count) {
    has_missed_ = false;
    for (std::uint32_t stack_id = 0; stack_id < capacity_; ++stack_id) {
        totals_[stack_id].blocks = 0;
        totals_[stack_id].bytes = 0;
    }
    // Stack ids start at 1.
    if (std::uint64_t{stack_count} + spare_stacks / 2 < capacity_) {
        return true;
    }
    const std::uint64_t wanted = std::uint64_t{stack_count} + stack_count / 2 + spare_stacks;
    const auto new_capacity = static_cast<std::uint32_t>(wanted < UINT32_MAX ? wanted : UINT32_MAX);
    auto* const grown =
        static_cast<Total*>(allocate_zeroed(allocator_, new_capacity, sizeof(Total)));
    if (grown == nullptr) {
        return false;
    }
    for (std::uint32_t stack_id = 0; stack_id < capacity_; ++stack_id) {
        grown[stack_id] = totals_[stack_id];
    }
    if (totals_ != nullptr) {
        allocator_.deallocate(totals_, allocator_.context);
    }
    totals_ = grown;
    capacity_ = new_capacity;
    return true;
}

}  // namespace mlt::core
