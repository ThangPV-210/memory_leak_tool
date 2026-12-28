#include "runtime/loaded_modules.h"

#include <psapi.h>

namespace mlt::runtime {

namespace {

// The number of loaded modules, which may be more than fit, or 0 on failure.
std::size_t list_modules(HMODULE* modules, std::size_t capacity) {
    DWORD needed_bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), modules,
                               static_cast<DWORD>(capacity * sizeof(HMODULE)), &needed_bytes)) {
        return 0;
    }
    return needed_bytes / sizeof(HMODULE);
}

}  // namespace

LoadedModules::~LoadedModules() { release(); }

bool LoadedModules::reserve(const core::RawAllocator& allocator, std::size_t first_capacity) {
    allocator_ = allocator;
    for (std::size_t capacity = first_capacity;;) {
        modules_ = static_cast<HMODULE*>(
            allocator_.allocate(capacity * sizeof(HMODULE), allocator_.context));
        if (modules_ == nullptr) {
            return false;
        }
        const std::size_t loaded_count = list_modules(modules_, capacity);
        if (loaded_count != 0 && loaded_count * 2 <= capacity) {
            capacity_ = capacity;
            return true;
        }
        release();
        if (loaded_count == 0) {
            return false;
        }
        capacity = loaded_count * 2;
    }
}

bool LoadedModules::read() {
    const std::size_t loaded_count = list_modules(modules_, capacity_);
    size_ = loaded_count < capacity_ ? loaded_count : capacity_;
    return loaded_count != 0 && loaded_count <= capacity_;
}

void LoadedModules::release() {
    if (modules_ != nullptr) {
        allocator_.deallocate(modules_, allocator_.context);
        modules_ = nullptr;
    }
}

}  // namespace mlt::runtime
