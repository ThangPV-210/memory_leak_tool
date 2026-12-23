#include "core/late_drops.h"

namespace mlt::core {

void LateDropLog::init(LateDrop* slots, std::size_t capacity) {
    slots_ = slots;
    capacity_ = slots == nullptr ? 0 : capacity;
}

void LateDropLog::add_free(const void* ptr) {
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
    drop.new_ptr = new_ptr;
    drop.size = size;
    drop.state.store(new_ptr == nullptr ? LateDropState::resize_failed : LateDropState::resized,
                     std::memory_order_release);
}

LateDrop* LateDropLog::claim() {
    const std::size_t index = claimed_count_.fetch_add(1, std::memory_order_acq_rel);
    return index < capacity_ ? &slots_[index] : nullptr;
}

void LateDropLog::publish(LateDrop& drop, LateDropState state) {
    drop.state.store(state, std::memory_order_release);
    open_count_.fetch_add(1, std::memory_order_acq_rel);
}

}  // namespace mlt::core
