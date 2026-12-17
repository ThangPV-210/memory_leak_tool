#pragma once

#include <cstddef>

namespace mlt::core {

// Memory source for core containers; the runtime plugs in its private heap.
struct RawAllocator {
    void* (*allocate)(std::size_t bytes, void* context);
    void (*deallocate)(void* ptr, void* context);
    void* context;
};

RawAllocator malloc_allocator();

// Returns nullptr on overflow or allocation failure.
void* allocate_zeroed(const RawAllocator& allocator, std::size_t count, std::size_t element_size);

}  // namespace mlt::core
