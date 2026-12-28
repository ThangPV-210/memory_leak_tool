#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "core/raw_allocator.h"

namespace mlt::test {

// Counts live blocks and fails on demand.
struct CountingAllocator {
    std::size_t live_blocks = 0;
    std::size_t total_allocations = 0;
    bool should_fail = false;
    // Allocations after this many fail too.
    std::size_t allocation_limit = SIZE_MAX;

    core::RawAllocator raw() { return {&allocate, &deallocate, this}; }

    static void* allocate(std::size_t bytes, void* context) {
        auto* self = static_cast<CountingAllocator*>(context);
        if (self->should_fail || self->total_allocations >= self->allocation_limit) {
            return nullptr;
        }
        ++self->live_blocks;
        ++self->total_allocations;
        return std::malloc(bytes);
    }

    static void deallocate(void* ptr, void* context) {
        --static_cast<CountingAllocator*>(context)->live_blocks;
        std::free(ptr);
    }
};

// Distinct 16-byte aligned addresses that are never dereferenced.
inline const void* fake_ptr(std::size_t index) {
    return reinterpret_cast<const void*>(std::uintptr_t{0x10000} + index * 16);
}

}  // namespace mlt::test
