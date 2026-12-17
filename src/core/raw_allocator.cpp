#include "core/raw_allocator.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace mlt::core {

namespace {

void* malloc_allocate(std::size_t bytes, void*) { return std::malloc(bytes); }

void malloc_deallocate(void* ptr, void*) { std::free(ptr); }

}  // namespace

RawAllocator malloc_allocator() { return {&malloc_allocate, &malloc_deallocate, nullptr}; }

void* allocate_zeroed(const RawAllocator& allocator, std::size_t count, std::size_t element_size) {
    if (element_size != 0 && count > SIZE_MAX / element_size) {
        return nullptr;
    }
    const std::size_t bytes = count * element_size;
    void* block = allocator.allocate(bytes, allocator.context);
    if (block != nullptr) {
        std::memset(block, 0, bytes);
    }
    return block;
}

}  // namespace mlt::core
