#include "core/ptr_table.h"

#include "core/hash.h"

namespace mlt::core {

namespace {

constexpr std::size_t initial_capacity = 128;

}  // namespace

PtrTable::PtrTable(RawAllocator allocator) : allocator_(allocator) {}

PtrTable::~PtrTable() {
    if (slots_ != nullptr) {
        allocator_.deallocate(slots_, allocator_.context);
    }
}

std::size_t PtrTable::home_of(std::uintptr_t key) const {
    return static_cast<std::size_t>(mix64(key)) & (capacity_ - 1);
}

std::size_t PtrTable::probe(std::uintptr_t key) const {
    const std::size_t mask = capacity_ - 1;
    std::size_t index = home_of(key);
    while (slots_[index].key != 0 && slots_[index].key != key) {
        index = (index + 1) & mask;
    }
    return index;
}

bool PtrTable::grow() {
    const std::size_t new_capacity = capacity_ == 0 ? initial_capacity : capacity_ * 2;
    auto* new_slots = static_cast<Slot*>(allocate_zeroed(allocator_, new_capacity, sizeof(Slot)));
    if (new_slots == nullptr) {
        return false;
    }
    Slot* old_slots = slots_;
    const std::size_t old_capacity = capacity_;
    slots_ = new_slots;
    capacity_ = new_capacity;
    for (std::size_t index = 0; index < old_capacity; ++index) {
        if (old_slots[index].key != 0) {
            slots_[probe(old_slots[index].key)] = old_slots[index];
        }
    }
    if (old_slots != nullptr) {
        allocator_.deallocate(old_slots, allocator_.context);
    }
    return true;
}

bool PtrTable::insert(const void* ptr, const AllocRecord& record) {
    bool was_replaced = false;
    AllocRecord replaced{};
    return insert(ptr, record, was_replaced, replaced);
}

bool PtrTable::insert(const void* ptr, const AllocRecord& record, bool& was_replaced,
                      AllocRecord& replaced) {
    was_replaced = false;
    const auto key = reinterpret_cast<std::uintptr_t>(ptr);
    if (key == 0) {
        return false;
    }
    std::size_t index = 0;
    if (capacity_ != 0) {
        index = probe(key);
        if (slots_[index].key == key) {
            was_replaced = true;
            replaced = slots_[index].record;
            slots_[index].record = record;
            return true;
        }
    }
    // Keep load factor at or below 0.7.
    if ((count_ + 1) * 10 > capacity_ * 7) {
        if (!grow()) {
            return false;
        }
        index = probe(key);
    }
    slots_[index].key = key;
    slots_[index].record = record;
    ++count_;
    return true;
}

const AllocRecord* PtrTable::find(const void* ptr) const {
    const auto key = reinterpret_cast<std::uintptr_t>(ptr);
    if (key == 0 || capacity_ == 0) {
        return nullptr;
    }
    const Slot& slot = slots_[probe(key)];
    return slot.key == key ? &slot.record : nullptr;
}

bool PtrTable::erase(const void* ptr, AllocRecord* removed) {
    const auto key = reinterpret_cast<std::uintptr_t>(ptr);
    if (key == 0 || capacity_ == 0) {
        return false;
    }
    const std::size_t index = probe(key);
    if (slots_[index].key != key) {
        return false;
    }
    if (removed != nullptr) {
        *removed = slots_[index].record;
    }
    erase_at(index);
    return true;
}

void PtrTable::erase_at(std::size_t hole) {
    const std::size_t mask = capacity_ - 1;
    for (std::size_t next = (hole + 1) & mask; slots_[next].key != 0; next = (next + 1) & mask) {
        // Shift back unless the entry's home lies cyclically in (hole, next].
        const std::size_t home = home_of(slots_[next].key);
        const bool stays =
            hole <= next ? (hole < home && home <= next) : (hole < home || home <= next);
        if (!stays) {
            slots_[hole] = slots_[next];
            hole = next;
        }
    }
    slots_[hole].key = 0;
    --count_;
}

}  // namespace mlt::core
