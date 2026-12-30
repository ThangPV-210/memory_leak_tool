#include "core/late_drops.h"

namespace mlt::core {

void LateDropLog::init(LateDrop* slots, std::size_t capacity) {
    slots_ = slots;
    capacity_ = slots == nullptr ? 0 : capacity;
}

void LateDropLog::add_alloc(const void* ptr) {
    alloc_slot(ptr).store(ptr, std::memory_order_relaxed);
    has_allocs_.store(true, std::memory_order_relaxed);
}

std::size_t LateDropLog::alloc_count() const {
    std::size_t count = 0;
    if (has_allocs()) {
        for (const std::atomic<const void*>& slot : allocs_) {
            count += slot.load(std::memory_order_relaxed) != nullptr ? 1 : 0;
        }
    }
    return count;
}

void LateDropLog::add_free(const void* ptr) {
    if (take_alloc(ptr)) {
        return;
    }
    LateDrop* const drop = claim();
    if (drop == nullptr) {
        return;
    }
    drop->ptr = ptr;
    publish(*drop, LateDropState::freed);
}

LateDrop* LateDropLog::begin_resize(const void* ptr) {
    LateDrop* const drop = claim();
    if (drop != nullptr) {
        drop->ptr = ptr;
        publish(*drop, LateDropState::resizing);
    }
    return drop;
}

void LateDropLog::add_block(const void* ptr, std::size_t size, const AllocRecord& record) {
    take_alloc(ptr);
    LateDrop* const drop = claim();
    if (drop == nullptr) {
        return;
    }
    drop->ptr = ptr;
    drop->size = size;
    drop->record = record;
    publish(*drop, LateDropState::tracked);
}

void LateDropLog::add_heap(const void* heap, LateDropState state) {
    LateDrop* const drop = claim();
    if (drop == nullptr) {
        return;
    }
    drop->ptr = heap;
    publish(*drop, state);
}

// Counted already when the resize began.
void LateDropLog::end_resize(LateDrop& drop, const void* new_ptr, std::size_t size) {
    take_alloc(new_ptr);
    drop.new_ptr = new_ptr;
    drop.size = size;
    drop.state.store(new_ptr == nullptr ? LateDropState::resize_failed : LateDropState::resized,
                     std::memory_order_release);
}

std::atomic<const void*>& LateDropLog::alloc_slot(const void* ptr) {
    // Heap blocks are 16-byte aligned.
    return allocs_[(reinterpret_cast<std::uintptr_t>(ptr) / 16) % alloc_slot_count];
}

bool LateDropLog::take_known_alloc(const void* ptr) {
    const void* expected = ptr;
    return ptr != nullptr &&
           alloc_slot(ptr).compare_exchange_strong(expected, nullptr, std::memory_order_relaxed);
}

LateDrop* LateDropLog::claim() {
    const std::size_t index = claimed_count_.fetch_add(1, std::memory_order_acq_rel);
    return index < capacity_ ? &slots_[index] : nullptr;
}

void LateDropLog::publish(LateDrop& drop, LateDropState state) {
    open_count_.fetch_add(1, std::memory_order_acq_rel);
    drop.state.store(state, std::memory_order_release);
}

}  // namespace mlt::core
