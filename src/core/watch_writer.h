#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "core/raw_allocator.h"
#include "core/watch_protocol.h"

namespace mlt::core {

// Builds one frame at a time in memory of its own, which it keeps for the next frame.
class WatchWriter {
public:
    explicit WatchWriter(RawAllocator allocator) : allocator_(allocator) {}
    ~WatchWriter();
    WatchWriter(const WatchWriter&) = delete;
    WatchWriter& operator=(const WatchWriter&) = delete;

    void begin(WatchFrameKind kind);
    void put(const void* bytes, std::size_t count);
    template <class Value>
    void put(const Value& value) {
        static_assert(std::is_trivially_copyable_v<Value>);
        put(&value, sizeof(value));
    }
    // Replaces a value that was put at this offset of the payload.
    template <class Value>
    void replace(std::size_t offset, const Value& value) {
        static_assert(std::is_trivially_copyable_v<Value>);
        replace_bytes(sizeof(WatchFrameHeader) + offset, &value, sizeof(value));
    }
    // False when the frame got too large or memory ran out; it must not be sent then.
    bool finish();

    const unsigned char* data() const { return data_; }
    std::size_t size() const { return size_; }

private:
    bool reserve(std::size_t capacity);
    void replace_bytes(std::size_t position, const void* bytes, std::size_t count);

    RawAllocator allocator_;
    unsigned char* data_ = nullptr;
    std::size_t size_ = 0;
    std::size_t capacity_ = 0;
    bool has_failed_ = false;
};

}  // namespace mlt::core
