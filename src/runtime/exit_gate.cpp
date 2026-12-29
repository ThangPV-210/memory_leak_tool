#include "runtime/exit_gate.h"

#include <winternl.h>

namespace mlt::runtime {

HookSlot hook_slots[hook_slot_count];
std::atomic<DWORD> exiting_thread_id{0};
std::atomic<DWORD> record_gate_thread_id{0};
std::atomic<bool> scan_waits_for_resizes{false};

namespace {

constexpr ULONGLONG drain_timeout_ms = 1000;
// Outlasts the drain, then frees the threads in case the exiting thread waits for one of them.
constexpr ULONGLONG hold_timeout_ms = 2000;

std::atomic<ULONGLONG> hold_deadline{0};

int active_call_count() {
    int count = 0;
    for (const HookSlot& slot : hook_slots) {
        count += slot.active_calls + slot.active_record_calls;
        if (scan_waits_for_resizes) {
            count += slot.active_resizes;
        }
    }
    return count;
}

bool has_active_record_call() {
    for (const HookSlot& slot : hook_slots) {
        if (slot.active_record_calls != 0) {
            return true;
        }
    }
    return false;
}

}  // namespace

// The PEB member is undocumented, so a failed read counts as not holding the lock.
bool holds_loader_lock() {
    constexpr std::size_t loader_lock_offset = 0x110;
    const auto* const peb =
        reinterpret_cast<const unsigned char*>(NtCurrentTeb()->ProcessEnvironmentBlock);
    const HANDLE process = GetCurrentProcess();
    const RTL_CRITICAL_SECTION* loader_lock = nullptr;
    RTL_CRITICAL_SECTION lock_state{};
    if (!ReadProcessMemory(process, peb + loader_lock_offset, &loader_lock, sizeof(loader_lock),
                           nullptr) ||
        loader_lock == nullptr ||
        !ReadProcessMemory(process, loader_lock, &lock_state, sizeof(lock_state), nullptr)) {
        return false;
    }
    return HandleToULong(lock_state.OwningThread) == GetCurrentThreadId();
}

bool is_holding_up_exit() {
    const DWORD exiting_thread = record_gate_thread_id;
    // ExitProcess needs the loader lock.
    return exiting_thread != 0 && (exiting_thread == GetCurrentThreadId() || holds_loader_lock());
}

void hold_at_gate(HookSlot& slot) {
    if (exiting_thread_id == GetCurrentThreadId()) {
        return;
    }
    // ExitProcess needs the loader lock, so holding its owner would hold the exit too.
    if (holds_loader_lock()) {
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
    record_gate_thread_id = GetCurrentThreadId();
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

void close_exit_gate_for_scan(bool caller_in_hook) {
    scan_waits_for_resizes = true;
    close_exit_gate(caller_in_hook);
}

bool close_record_gate(ULONGLONG deadline) {
    record_gate_thread_id = GetCurrentThreadId();
    while (has_active_record_call()) {
        if (GetTickCount64() >= deadline) {
            return false;
        }
        Sleep(0);
    }
    return true;
}

}  // namespace mlt::runtime
