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

// Brackets every outermost hook call. Once the gate is closed, new callers are held, so
// ExitProcess does not kill them while they hold a CRT or mlt lock.
inline HookSlot& enter_hook() {
    HookSlot& slot = current_hook_slot();
    // Counted before the gate is read, so close_exit_gate sees every thread that got past it.
    ++slot.active_calls;
    if (exiting_thread_id != 0) {
        hold_at_gate(slot);
    }
    return slot;
}

inline void leave_hook(HookSlot& slot) { --slot.active_calls; }

// Waits at most one second for other threads to leave their hooks; false on timeout.
// caller_in_hook tells whether the calling thread itself is inside a hook.
bool close_exit_gate(bool caller_in_hook);

}  // namespace mlt::runtime
