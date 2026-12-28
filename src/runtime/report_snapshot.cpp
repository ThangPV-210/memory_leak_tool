#include "runtime/report_snapshot.h"

#include <cstring>

namespace mlt::runtime {

void ReportSnapshot::append(std::string_view line) {
    if (truncated_ || length_ + line.size() > max_size_) {
        truncated_ = true;
        return;
    }
    if (length_ + line.size() > capacity_) {
        // The first capacity already holds the longest line, so doubling always makes room.
        const std::size_t new_capacity = capacity_ == 0 ? initial_snapshot_capacity : capacity_ * 2;
        auto* const new_text =
            static_cast<char*>(allocator_.allocate(new_capacity, allocator_.context));
        if (new_text == nullptr) {
            truncated_ = true;
            return;
        }
        if (text_ != nullptr) {
            std::memcpy(new_text, text_, length_);
            allocator_.deallocate(text_, allocator_.context);
        }
        text_ = new_text;
        capacity_ = new_capacity;
    }
    std::memcpy(text_ + length_, line.data(), line.size());
    length_ += line.size();
}

void ReportSnapshot::release() {
    if (text_ != nullptr) {
        allocator_.deallocate(text_, allocator_.context);
    }
    text_ = nullptr;
    length_ = 0;
    capacity_ = 0;
    truncated_ = false;
}

}  // namespace mlt::runtime
