#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/ptr_table.h"

namespace mlt::core {

enum class LateDropState : std::uint32_t {
    empty,
    freed,
    resizing,
    resized,
    resize_failed,
    tracked,
    heap_dying,
    heap_destroyed,
    heap_kept,
};

// One change that a thread could not make to the records itself.
struct LateDrop {
    std::atomic<LateDropState> state{LateDropState::empty};
    // These three belong to the reader.
    bool is_detached = false;
    bool was_tracked = false;
    std::uint32_t next_unfinished = 0;
    // A block, or a heap for the heap states.
    const void* ptr = nullptr;
    const void* new_ptr = nullptr;
    std::size_t size = 0;
    AllocRecord record{};
};
static_assert(sizeof(LateDrop) <= 64, "the log holds one for every late call");

// Fixed log that threads fill without a lock, a wait or an allocation.
// Each change is written before the real call, so nobody can get a freed address before its entry.
class LateDropLog {
public:
    // Zeroed memory is a valid empty log; without memory the log is full from the start.
    void init(LateDrop* slots, std::size_t capacity);

    // A block without a record: its own free then needs no entry, however often a thread does this.
    void add_alloc(const void* ptr);
    // True once for a block of add_alloc. Call it too when the address is about to get a record.
    bool take_alloc(const void* ptr) {
        return has_allocs_.load(std::memory_order_relaxed) && take_known_alloc(ptr);
    }

    // The blocks of add_alloc that are still known; one pushed out by another is not counted.
    std::size_t alloc_count() const;
    // True once a block got no record.
    bool has_allocs() const { return has_allocs_.load(std::memory_order_relaxed); }

    // begin_resize returns null when the log is full.
    void add_free(const void* ptr);
    LateDrop* begin_resize(const void* ptr);
    void add_block(const void* ptr, std::size_t size, const AllocRecord& record);
    // The state is heap_dying, heap_destroyed or heap_kept.
    void add_heap(const void* heap, LateDropState state);
    // A null new_ptr means that the resize failed and the old block lives on.
    void end_resize(LateDrop& drop, const void* new_ptr, std::size_t size);

    bool has_open() const { return open_count_.load(std::memory_order_acquire) != 0; }
    // True once a change found no room; known before its thread makes the real call.
    bool is_full() const { return claimed_count_.load(std::memory_order_acquire) > capacity_; }

    // Applies every finished entry; calls need a lock, but threads may keep adding meanwhile.
    // Each entry is read once, and again on each call only while it is unfinished.
    // tracked_ptr is the address about to get a new record, or null.
    // The target has erase(ptr, record), insert(ptr, size, record) and apply_heap(heap, state).
    template <class Target>
    void apply(Target& target, const void* tracked_ptr) {
        const std::size_t claimed_count = claimed_count_.load(std::memory_order_acquire);
        const std::size_t end = claimed_count < capacity_ ? claimed_count : capacity_;
        std::uint32_t* link = &first_unfinished_;
        while (*link != no_entry) {
            LateDrop& drop = slots_[*link];
            if (apply_one(target, drop, *link, tracked_ptr)) {
                open_count_.fetch_sub(1, std::memory_order_release);
                *link = drop.next_unfinished;
            } else {
                link = &drop.next_unfinished;
            }
        }
        for (; read_count_ < end; ++read_count_) {
            LateDrop& drop = slots_[read_count_];
            if (apply_one(target, drop, read_count_, tracked_ptr)) {
                open_count_.fetch_sub(1, std::memory_order_release);
            } else {
                drop.next_unfinished = no_entry;
                *link = static_cast<std::uint32_t>(read_count_);
                link = &drop.next_unfinished;
            }
        }
    }

    // Call after apply, once every other thread is gone: their unfinished entries stay so.
    void drop_unfinished() {
        first_unfinished_ = no_entry;
        open_count_.store(0, std::memory_order_release);
    }

private:
    static constexpr std::size_t alloc_slot_count = 8192;

    std::atomic<const void*>& alloc_slot(const void* ptr);
    bool take_known_alloc(const void* ptr);
    static constexpr std::uint32_t no_entry = UINT32_MAX;

    LateDrop* claim();
    void publish(LateDrop& drop, LateDropState state);

    template <class Target>
    static void detach(Target& target, LateDrop& drop) {
        if (!drop.is_detached) {
            drop.was_tracked = target.erase(drop.ptr, drop.record);
            drop.is_detached = true;
        }
    }

    // The old address of a running resize was given out again, so its record belongs to the resize.
    template <class Target>
    void detach_resizes_of(Target& target, const void* ptr, std::size_t end) {
        for (std::uint32_t index = first_unfinished_; index < end;
             index = slots_[index].next_unfinished) {
            LateDrop& drop = slots_[index];
            if (drop.state.load(std::memory_order_acquire) == LateDropState::resizing &&
                drop.ptr == ptr) {
                detach(target, drop);
            }
        }
    }

    // Returns false for an entry that stays open.
    template <class Target>
    bool apply_one(Target& target, LateDrop& drop, std::size_t index, const void* tracked_ptr) {
        const LateDropState state = drop.state.load(std::memory_order_acquire);
        AllocRecord old_record{};
        switch (state) {
            // Still being written: its thread has not touched the block yet, so never wait.
            case LateDropState::empty:
                return false;
            case LateDropState::freed:
                detach_resizes_of(target, drop.ptr, index);
                target.erase(drop.ptr, old_record);
                return true;
            case LateDropState::resizing:
                if (drop.ptr == tracked_ptr) {
                    detach(target, drop);
                }
                return false;
            case LateDropState::resized:
                detach(target, drop);
                if (drop.was_tracked) {
                    target.insert(drop.new_ptr, drop.size, drop.record);
                }
                return true;
            case LateDropState::resize_failed:
                return true;
            case LateDropState::tracked:
                target.insert(drop.ptr, drop.size, drop.record);
                return true;
            case LateDropState::heap_dying:
            case LateDropState::heap_destroyed:
            case LateDropState::heap_kept:
                target.apply_heap(drop.ptr, state);
                return true;
        }
        return false;
    }

    LateDrop* slots_ = nullptr;
    std::size_t capacity_ = 0;
    // Only the reader uses these two. Entries before read_count_ are applied or in the list of
    // unfinished ones, which is in log order.
    std::size_t read_count_ = 0;
    std::uint32_t first_unfinished_ = no_entry;
    std::atomic<std::size_t> claimed_count_{0};
    std::atomic<bool> has_allocs_{false};
    // A block pushed out by another one only costs an entry when it is freed.
    std::atomic<const void*> allocs_[alloc_slot_count] = {};
    // Raised before the entry shows, so an entry that can be applied is never missed.
    std::atomic<std::size_t> open_count_{0};
};

}  // namespace mlt::core
