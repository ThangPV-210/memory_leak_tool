#pragma once

#include <cstddef>
#include <string_view>

#include "core/raw_allocator.h"

namespace mlt::runtime {

constexpr std::size_t initial_snapshot_capacity = 16 * 1024;
constexpr std::size_t max_snapshot_size = 1024 * 1024;

// Report lines kept for a later print, freed only by release; whole lines past the limit, or past
// the free memory, are dropped.
class ReportSnapshot {
public:
    explicit ReportSnapshot(core::RawAllocator allocator, std::size_t max_size = max_snapshot_size)
        : allocator_(allocator), max_size_(max_size) {}

    // A line must fit in the initial capacity.
    void append(std::string_view line);

    void release();

    std::string_view text() const { return {text_, length_}; }
    bool truncated() const { return truncated_; }

private:
    core::RawAllocator allocator_;
    std::size_t max_size_;
    char* text_ = nullptr;
    std::size_t length_ = 0;
    std::size_t capacity_ = 0;
    bool truncated_ = false;
};

}  // namespace mlt::runtime
