#pragma once

#include <cstddef>
#include <cstdint>

#include "core/block_kind.h"
#include "core/raw_allocator.h"

namespace mlt::core {

struct AllocRecord {
    std::size_t size;
    std::uint64_t seq;  // Grows with allocation time; values have gaps.
    std::uint32_t stack_id;
    BlockKind kind = BlockKind::malloc_block;
};

// Open-addressing map from block address to record; not thread-safe.
class PtrTable {
public:
    explicit PtrTable(RawAllocator allocator = malloc_allocator());
    ~PtrTable();
    PtrTable(const PtrTable&) = delete;
    PtrTable& operator=(const PtrTable&) = delete;

    // Returns false for nullptr or when growing fails.
    bool insert(const void* ptr, const AllocRecord& record);
    // Also tells whether an older record was there, and copies it out.
    bool insert(const void* ptr, const AllocRecord& record, bool& was_replaced,
                AllocRecord& replaced);
    const AllocRecord* find(const void* ptr) const;
    bool erase(const void* ptr, AllocRecord* removed = nullptr);

    template <class Visitor>
    void for_each(Visitor&& visit) const {
        for (std::size_t index = 0; index < capacity_; ++index) {
            if (slots_[index].key != 0) {
                visit(reinterpret_cast<const void*>(slots_[index].key), slots_[index].record);
            }
        }
    }

    std::size_t size() const { return count_; }
    std::size_t capacity() const { return capacity_; }

private:
    struct Slot {
        std::uintptr_t key;  // 0 marks an empty slot.
        AllocRecord record;
    };

    std::size_t home_of(std::uintptr_t key) const;
    std::size_t probe(std::uintptr_t key) const;
    bool grow();

    RawAllocator allocator_;
    Slot* slots_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t count_ = 0;
};

}  // namespace mlt::core
