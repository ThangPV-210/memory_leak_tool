#pragma once

#include <cstddef>
#include <cstdint>

#include "core/block_kind.h"

namespace mlt::core {

enum class ErrorCode : std::uint8_t { double_free = 2, mismatched_free = 3, invalid_free = 4 };

struct MemoryError {
    ErrorCode code;
    BlockKind kind;
    ReleaseForm form;
    const void* ptr;
    std::size_t size;
    // Return address of the bad call.
    const void* caller;
    std::uint32_t stack_id;
    std::uint32_t alloc_stack_id;
    // Stack of the first free of a double free, when it was captured.
    std::uint32_t free_stack_id;
    std::uint64_t count;
};

constexpr std::size_t max_logged_errors = 256;

// Fixed-size list of distinct errors; not thread-safe.
class ErrorLog {
public:
    // Merges repeats from the same place; returns true only for a new entry.
    bool add(const MemoryError& error);

    std::size_t size() const { return size_; }
    const MemoryError& at(std::size_t index) const { return errors_[index]; }
    // Counts repeats and dropped errors too.
    std::uint64_t total_count() const { return total_count_; }
    // Errors that found the list full.
    std::uint64_t dropped_count() const { return dropped_count_; }

private:
    MemoryError errors_[max_logged_errors]{};
    std::size_t size_ = 0;
    std::uint64_t total_count_ = 0;
    std::uint64_t dropped_count_ = 0;
};

}  // namespace mlt::core
