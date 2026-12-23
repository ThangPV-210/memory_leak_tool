#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>

namespace mlt::runtime {

constexpr std::size_t hook_slot_count = 64;
constexpr std::size_t cache_line_size = 64;

// One cache line per slot, so threads do not contend on a shared counter.
struct alignas(cache_line_size) HookSlot {
    std::atomic<int> active_calls{0};
    char padding[cache_line_size - sizeof(std::atomic<int>)] = {};
};

extern HookSlot hook_slots[hook_slot_count];
extern std::atomic<DWORD> exiting_thread_id;

inline HookSlot& current_hook_slot() {
    // Windows thread ids are multiples of 4.
    return hook_slots[(GetCurrentThreadId() / 4) % hook_slot_count];
}

// Keeps another thread than the exiting one out of the hooks for a limited time.
void hold_at_gate(HookSlot& slot);

// Holds new callers once the gate is closed, so none is killed while holding a CRT or mlt lock.
inline HookSlot& enter_hook() {
    HookSlot& slot = current_hook_slot();
    // Counted before the gate is read, so close_exit_gate sees every thread that got past it.
    ++slot.active_calls;
    if (exiting_thread_id != 0) {
        hold_at_gate(slot);
    }
    return slot;
}

// For hooks in Windows DLLs, whose caller may own a lock the exit needs: never holds the thread.
// Null once another thread is exiting; the caller must then log its change instead.
// Between this and leave_hook only mlt locks may be taken, so close_exit_gate never waits long.
inline HookSlot* try_enter_hook() {
    const auto is_shut_out = [] {
        const DWORD exiting_thread = exiting_thread_id;
        return exiting_thread != 0 && exiting_thread != GetCurrentThreadId();
    };
    if (is_shut_out()) {
        return nullptr;
    }
    HookSlot& slot = current_hook_slot();
    ++slot.active_calls;
    // The gate may have closed before this thread was counted.
    if (is_shut_out()) {
        --slot.active_calls;
        return nullptr;
    }
    return &slot;
}

inline void leave_hook(HookSlot& slot) { --slot.active_calls; }

bool holds_loader_lock();

// False when threads other than the caller are still inside a hook after one second.
bool close_exit_gate(bool caller_in_hook);

}  // namespace mlt::runtime
