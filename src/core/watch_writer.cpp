#include "core/watch_writer.h"

#include <cstring>

namespace mlt::core {

namespace {

constexpr std::size_t initial_capacity = 64 * 1024;
constexpr std::size_t max_frame_size = sizeof(WatchFrameHeader) + max_watch_payload_size;

}  // namespace

WatchWriter::~WatchWriter() {
    if (data_ != nullptr) {
        allocator_.deallocate(data_, allocator_.context);
    }
}

void WatchWriter::begin(WatchFrameKind kind) {
    size_ = 0;
    has_failed_ = false;
    put(WatchFrameHeader{0, kind});
}

void WatchWriter::put(const void* bytes, std::size_t count) {
    if (has_failed_ || count > max_frame_size - size_ || !reserve(size_ + count)) {
        has_failed_ = true;
        return;
    }
    std::memcpy(data_ + size_, bytes, count);
    size_ += count;
}

bool WatchWriter::finish() {
    const auto payload_size = static_cast<std::uint32_t>(size_ - sizeof(WatchFrameHeader));
    replace_bytes(offsetof(WatchFrameHeader, payload_size), &payload_size, sizeof(payload_size));
    return !has_failed_;
}

void WatchWriter::replace_bytes(std::size_t position, const void* bytes, std::size_t count) {
    if (!has_failed_) {
        std::memcpy(data_ + position, bytes, count);
    }
}

bool WatchWriter::reserve(std::size_t capacity) {
    if (capacity <= capacity_) {
        return true;
    }
    std::size_t new_capacity = capacity_ == 0 ? initial_capacity : capacity_;
    while (new_capacity < capacity) {
        new_capacity *= 2;
    }
    auto* const grown =
        static_cast<unsigned char*>(allocator_.allocate(new_capacity, allocator_.context));
    if (grown == nullptr) {
        return false;
    }
    if (data_ != nullptr) {
        std::memcpy(grown, data_, size_);
        allocator_.deallocate(data_, allocator_.context);
    }
    data_ = grown;
    capacity_ = new_capacity;
    return true;
}

}  // namespace mlt::core
