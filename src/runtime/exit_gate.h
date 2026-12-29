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
    // Calls between try_enter_hook and leave_record_hook.
    std::atomic<int> active_record_calls{0};
    // Resizes in Windows DLLs whose block has no record meanwhile. They may run for any time.
    std::atomic<int> active_resizes{0};
    char padding[cache_line_size - 3 * sizeof(std::atomic<int>)] = {};
};

extern HookSlot hook_slots[hook_slot_count];
extern std::atomic<DWORD> exiting_thread_id;
// Set with exiting_thread_id, or alone by close_record_gate.
extern std::atomic<DWORD> record_gate_thread_id;
// Set by close_exit_gate_for_scan, before the gate closes.
extern std::atomic<bool> scan_waits_for_resizes;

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

// For hooks in Windows DLLs and /MT modules, whose caller may own a lock the exit needs: never
// holds the thread. Null once another thread is exiting; the caller must then log its change
// instead. Between this and leave_record_hook only mlt locks may be taken, and by /MT modules those
// of the heap, so closing never waits long.
inline HookSlot* try_enter_hook() {
    const auto is_shut_out = [] {
        const DWORD exiting_thread = record_gate_thread_id;
        return exiting_thread != 0 && exiting_thread != GetCurrentThreadId();
    };
    if (is_shut_out()) {
        return nullptr;
    }
    HookSlot& slot = current_hook_slot();
    // Counted before the gate is read again; the closing thread does both in the other order.
    ++slot.active_record_calls;
    if (is_shut_out()) {
        --slot.active_record_calls;
        return nullptr;
    }
    return &slot;
}

inline void leave_hook(HookSlot& slot) { --slot.active_calls; }
inline void leave_record_hook(HookSlot& slot) { --slot.active_record_calls; }

bool holds_loader_lock();

// True for a caller that the exit waits for, once a gate is closed: it must never wait for good.
bool is_holding_up_exit();

// False when threads other than the caller are still inside a hook after one second.
bool close_exit_gate(bool caller_in_hook);
// The same right before the blocks are read: also waits for the active resizes, in the same second.
void close_exit_gate_for_scan(bool caller_in_hook);

// Turns away only the hooks that try_enter_hook opens, so no thread is held. ExitProcess then kills
// none of them inside a registry lock. False when a call is still running at the deadline.
bool close_record_gate(ULONGLONG deadline);

}  // namespace mlt::runtime
