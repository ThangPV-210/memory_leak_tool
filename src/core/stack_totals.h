#pragma once

#include <cstddef>
#include <cstdint>

#include "core/raw_allocator.h"

namespace mlt::core {

// Adds up the live blocks of each stack in an array indexed by stack id. add allocates nothing, so
// it may run under a lock.
class StackTotals {
public:
    struct Total {
        std::uint64_t blocks;
        std::uint64_t bytes;
        // Stays set across start, unlike the counts.
        bool is_sent;
    };

    explicit StackTotals(RawAllocator allocator) : allocator_(allocator) {}
    ~StackTotals();
    StackTotals(const StackTotals&) = delete;
    StackTotals& operator=(const StackTotals&) = delete;

    // Clears the counts and makes room for these stacks, and for new ones that come meanwhile.
    // False when memory ran out; there may be less room then.
    bool start(std::uint32_t stack_count);
    void add(std::uint32_t stack_id, std::size_t size) {
        if (stack_id >= capacity_) {
            has_missed_ = true;
            return;
        }
        ++totals_[stack_id].blocks;
        totals_[stack_id].bytes += size;
    }

    // True when add had no room for a stack.
    bool has_missed() const { return has_missed_; }
    std::uint32_t capacity() const { return capacity_; }
    Total& operator[](std::uint32_t stack_id) { return totals_[stack_id]; }

private:
    RawAllocator allocator_;
    Total* totals_ = nullptr;
    std::uint32_t capacity_ = 0;
    bool has_missed_ = false;
};

}  // namespace mlt::core
