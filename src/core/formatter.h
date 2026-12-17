#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::core {

constexpr std::size_t hex_dump_max_bytes = 16;
// Full 16-byte line plus the terminating NUL.
constexpr std::size_t hex_dump_line_size = 67;

// Appends to a fixed buffer, cuts at capacity, keeps it NUL-terminated, never allocates.
class Formatter {
public:
    Formatter(char* out, std::size_t capacity);

    void put(char ch);
    void put(std::string_view text);
    void put_decimal(std::uint64_t value);
    void put_thousands(std::uint64_t value);
    void put_bytes(std::uint64_t bytes);
    void put_hex_dump(const unsigned char* data, std::size_t length);

    std::size_t length() const { return length_; }

private:
    char* out_;
    std::size_t capacity_;
    std::size_t length_ = 0;
};

}  // namespace mlt::core
