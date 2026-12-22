#include "runtime/exit_gate.h"

namespace mlt::runtime {

HookSlot hook_slots[hook_slot_count];
std::atomic<DWORD> exiting_thread_id{0};

namespace {

constexpr ULONGLONG drain_timeout_ms = 1000;
// Outlasts the drain, then frees the threads in case the exiting thread waits for one of them.
constexpr ULONGLONG hold_timeout_ms = 2000;

std::atomic<ULONGLONG> hold_deadline{0};

int active_call_count() {
    int count = 0;
    for (const HookSlot& slot : hook_slots) {
        count += slot.active_calls;
    }
    return count;
}

}  // namespace

void hold_at_gate(HookSlot& slot) {
    if (exiting_thread_id == GetCurrentThreadId()) {
        return;
    }
    --slot.active_calls;
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG deadline = hold_deadline;
    if (now < deadline) {
        Sleep(static_cast<DWORD>(deadline - now));
    }
    ++slot.active_calls;
}

bool close_exit_gate(bool caller_in_hook) {
    const ULONGLONG start = GetTickCount64();
    hold_deadline = start + hold_timeout_ms;
    exiting_thread_id = GetCurrentThreadId();
    const int own_calls = caller_in_hook ? 1 : 0;
    while (active_call_count() != own_calls) {
        if (GetTickCount64() - start >= drain_timeout_ms) {
            return false;
        }
        Sleep(1);
    }
    return true;
}

}  // namespace mlt::runtime
