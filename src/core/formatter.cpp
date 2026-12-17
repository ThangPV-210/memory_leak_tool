#include "core/formatter.h"

#include <cstring>

namespace mlt::core {

namespace {

constexpr std::size_t max_decimal_digits = 20;

std::size_t reverse_digits(std::uint64_t value, char (&digits)[max_decimal_digits]) {
    std::size_t count = 0;
    do {
        digits[count++] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value != 0);
    return count;
}

}  // namespace

Formatter::Formatter(char* out, std::size_t capacity) : out_(out), capacity_(capacity) {
    if (capacity_ != 0) {
        out_[0] = '\0';
    }
}

void Formatter::put(char ch) {
    if (length_ + 1 >= capacity_) {
        return;
    }
    out_[length_++] = ch;
    out_[length_] = '\0';
}

void Formatter::put(std::string_view text) {
    if (capacity_ == 0) {
        return;
    }
    const std::size_t room = capacity_ - 1 - length_;
    const std::size_t count = text.size() < room ? text.size() : room;
    if (count == 0) {
        return;
    }
    std::memcpy(out_ + length_, text.data(), count);
    length_ += count;
    out_[length_] = '\0';
}

void Formatter::put_decimal(std::uint64_t value) {
    char digits[max_decimal_digits];
    for (std::size_t count = reverse_digits(value, digits); count > 0; --count) {
        put(digits[count - 1]);
    }
}

void Formatter::put_thousands(std::uint64_t value) {
    char digits[max_decimal_digits];
    for (std::size_t count = reverse_digits(value, digits); count > 0; --count) {
        put(digits[count - 1]);
        if (count - 1 > 0 && (count - 1) % 3 == 0) {
            put(',');
        }
    }
}

void Formatter::put_bytes(std::uint64_t bytes) {
    static const char* const unit_names[] = {"B", "KB", "MB", "GB"};
    constexpr std::size_t unit_count = sizeof(unit_names) / sizeof(unit_names[0]);
    if (bytes < 1024) {
        put_decimal(bytes);
        put(" B");
        return;
    }
    std::size_t unit = 1;
    std::uint64_t unit_bytes = 1024;
    while (unit + 1 < unit_count && bytes / 1024 >= unit_bytes) {
        ++unit;
        unit_bytes *= 1024;
    }
    // Integer rounding to one decimal keeps output locale independent.
    std::uint64_t whole = bytes / unit_bytes;
    std::uint64_t tenths = ((bytes % unit_bytes) * 10 + unit_bytes / 2) / unit_bytes;
    if (tenths == 10) {
        ++whole;
        tenths = 0;
    }
    if (whole == 1024 && unit + 1 < unit_count) {
        ++unit;
        whole = 1;
    }
    put_decimal(whole);
    put('.');
    put(static_cast<char>('0' + tenths));
    put(' ');
    put(unit_names[unit]);
}

void Formatter::put_hex_dump(const unsigned char* data, std::size_t length) {
    static const char hex_digits[] = "0123456789abcdef";
    const std::size_t shown = length < hex_dump_max_bytes ? length : hex_dump_max_bytes;
    for (std::size_t index = 0; index < hex_dump_max_bytes; ++index) {
        if (index == hex_dump_max_bytes / 2) {
            put(' ');
        }
        // Pad missing bytes so the ASCII column stays aligned.
        if (index < shown) {
            put(hex_digits[data[index] >> 4]);
            put(hex_digits[data[index] & 0x0f]);
            put(' ');
        } else {
            put("   ");
        }
    }
    put(' ');
    for (std::size_t index = 0; index < shown; ++index) {
        const unsigned char byte = data[index];
        put(byte >= 0x20 && byte < 0x7f ? static_cast<char>(byte) : '.');
    }
}

}  // namespace mlt::core
