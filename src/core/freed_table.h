#pragma once

#include <cstddef>
#include <cstdint>

#include "core/ptr_table.h"

namespace mlt::core {

struct FreedBlock {
    const void* ptr;  // Null marks an empty slot.
    std::size_t size;
    std::uint32_t alloc_stack_id;
    std::uint32_t free_stack_id;
};

constexpr unsigned freed_slot_bits = 16;
constexpr std::size_t freed_slot_count = std::size_t{1} << freed_slot_bits;

// Remembers recently freed blocks; a newer block with the same slot evicts the older one.
// Not thread-safe; callers lock per slot.
class FreedTable {
public:
    // The storage holds freed_slot_count zeroed slots.
    explicit FreedTable(FreedBlock* slots) : slots_(slots) {}

    // The high bits of mix64, which also pick the registry shard, so one shard lock guards a slot.
    static std::size_t slot_of(const void* ptr);

    void remember(const void* ptr, const AllocRecord& record, std::uint32_t free_stack_id);
    void forget(const void* ptr);
    bool find(const void* ptr, FreedBlock& found) const;

private:
    FreedBlock* slots_;
};

}  // namespace mlt::core
