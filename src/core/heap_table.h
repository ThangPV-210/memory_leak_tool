#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mlt::core {

constexpr std::uint16_t unknown_heap_id = 0;
constexpr std::size_t max_heap_slot_count = std::size_t{1} << 16;

// Numbers heaps, so a record can name its heap in 2 bytes.
// find and owns are lock-free; callers lock every other method.
class HeapTable {
public:
    using Slot = std::atomic<std::uintptr_t>;

    // Needs a power of two of zeroed slots; slot 0 stays unused, as its number means unknown.
    HeapTable(Slot* slots, std::size_t slot_count) : slots_(slots), slot_count_(slot_count) {}

    // Returns unknown_heap_id for a heap without a number, such as a retired one.
    std::uint16_t find(const void* heap) const;
    // True for a retired heap too.
    bool owns(const void* heap, std::uint16_t heap_id) const;

    // Returns unknown_heap_id when every number is taken.
    std::uint16_t add(const void* heap);

    // Hides the heap, but keeps its numbers from being given out again.
    // Returns false when the heap has none.
    bool retire(const void* heap);
    bool is_retired(const void* heap, std::uint16_t heap_id) const;
    // Undoes retire.
    void restore(const void* heap);
    // Frees the numbers of a retired heap; no record may use them any more.
    void release(const void* heap);

private:
    template <class Visitor>
    void walk_chain(std::uintptr_t key, Visitor&& visit) const;
    // Returns whether a slot was changed.
    bool replace_all(std::uintptr_t chain_key, std::uintptr_t from, std::uintptr_t to);
    std::size_t next_index(std::size_t index) const;
    std::size_t previous_index(std::size_t index) const;

    Slot* slots_;
    std::size_t slot_count_;
};

}  // namespace mlt::core
