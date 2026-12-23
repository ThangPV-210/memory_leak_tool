#include "core/heap_table.h"

#include "core/hash.h"

namespace mlt::core {

namespace {

// Slot values: empty, released, a heap address, or a heap address with the retired bit.
constexpr std::uintptr_t empty_slot = 0;
constexpr std::uintptr_t released_slot = 1;
// Heaps are page-aligned, so the bit is free.
constexpr std::uintptr_t retired_bit = 1;

std::uintptr_t key_of(const void* heap) { return reinterpret_cast<std::uintptr_t>(heap); }

// False for garbage handles that look like a slot marker.
bool is_heap_key(std::uintptr_t key) { return key != empty_slot && (key & retired_bit) == 0; }

}  // namespace

// Visits the slots the key may be in, up to the first empty one, until the visitor returns false.
template <class Visitor>
void HeapTable::walk_chain(std::uintptr_t key, Visitor&& visit) const {
    const std::size_t mask = slot_count_ - 1;
    const auto home = static_cast<std::size_t>(mix64(key));
    for (std::size_t step = 0; step < slot_count_; ++step) {
        const std::size_t index = (home + step) & mask;
        if (index == unknown_heap_id) {
            continue;
        }
        const std::uintptr_t value = slots_[index].load(std::memory_order_acquire);
        if (!visit(index, value) || value == empty_slot) {
            return;
        }
    }
}

std::uint16_t HeapTable::find(const void* heap) const {
    const std::uintptr_t key = key_of(heap);
    std::uint16_t found = unknown_heap_id;
    if (!is_heap_key(key)) {
        return found;
    }
    walk_chain(key, [&](std::size_t index, std::uintptr_t value) {
        if (value == key) {
            found = static_cast<std::uint16_t>(index);
        }
        return found == unknown_heap_id;
    });
    return found;
}

bool HeapTable::owns(const void* heap, std::uint16_t heap_id) const {
    return is_heap_key(key_of(heap)) &&
           (slots_[heap_id].load(std::memory_order_acquire) & ~retired_bit) == key_of(heap);
}

std::uint16_t HeapTable::add(const void* heap) {
    const std::uint16_t known_id = find(heap);
    const std::uintptr_t key = key_of(heap);
    if (known_id != unknown_heap_id || !is_heap_key(key)) {
        return known_id;
    }
    std::size_t free_index = unknown_heap_id;
    walk_chain(key, [&](std::size_t index, std::uintptr_t value) {
        if (value == empty_slot || value == released_slot) {
            free_index = index;
        }
        return free_index == unknown_heap_id;
    });
    if (free_index != unknown_heap_id) {
        slots_[free_index].store(key, std::memory_order_release);
    }
    return static_cast<std::uint16_t>(free_index);
}

bool HeapTable::replace_all(std::uintptr_t chain_key, std::uintptr_t from, std::uintptr_t to) {
    bool replaced = false;
    walk_chain(chain_key, [&](std::size_t index, std::uintptr_t value) {
        if (value == from) {
            slots_[index].store(to, std::memory_order_release);
            replaced = true;
        }
        return true;
    });
    return replaced;
}

bool HeapTable::retire(const void* heap) {
    const std::uintptr_t key = key_of(heap);
    return is_heap_key(key) && replace_all(key, key, key | retired_bit);
}

bool HeapTable::is_retired(const void* heap, std::uint16_t heap_id) const {
    return slots_[heap_id].load(std::memory_order_acquire) == (key_of(heap) | retired_bit);
}

void HeapTable::restore(const void* heap) {
    const std::uintptr_t key = key_of(heap);
    replace_all(key, key | retired_bit, key);
}

void HeapTable::release(const void* heap) {
    const std::uintptr_t key = key_of(heap);
    walk_chain(key, [&](std::size_t index, std::uintptr_t value) {
        if (value != (key | retired_bit)) {
            return true;
        }
        slots_[index].store(released_slot, std::memory_order_release);
        // Slots at the end of a chain become empty again, or chains would only ever grow.
        while (slots_[index] == released_slot && slots_[next_index(index)] == empty_slot) {
            slots_[index].store(empty_slot, std::memory_order_release);
            index = previous_index(index);
        }
        return true;
    });
}

std::size_t HeapTable::next_index(std::size_t index) const {
    return index + 1 == slot_count_ ? 1 : index + 1;
}

std::size_t HeapTable::previous_index(std::size_t index) const {
    return index == 1 ? slot_count_ - 1 : index - 1;
}

}  // namespace mlt::core
