#pragma once

#include <windows.h>

#include <cstddef>

#include "core/raw_allocator.h"

namespace mlt::runtime {

// The modules of this process, read into memory that is allocated ahead.
class LoadedModules {
public:
    LoadedModules() = default;
    ~LoadedModules();
    LoadedModules(const LoadedModules&) = delete;
    LoadedModules& operator=(const LoadedModules&) = delete;

    // Makes room for twice as many modules as are loaded now. Returns false without memory.
    bool reserve(const core::RawAllocator& allocator, std::size_t first_capacity);
    // Allocates nothing. Returns false when it cannot list every module.
    bool read();
    std::size_t capacity() const { return capacity_; }
    std::size_t size() const { return size_; }
    HMODULE operator[](std::size_t index) const { return modules_[index]; }

private:
    void release();

    core::RawAllocator allocator_{};
    HMODULE* modules_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t size_ = 0;
};

}  // namespace mlt::runtime
