#pragma once

#include "core/thread_locals.h"
#include "runtime/exit_gate.h"
#include "runtime/registry.h"

namespace mlt::runtime {

// Also passes through the exit gate, unless the hook is nested in another one.
class HookGuard : public ReentryGuard {
public:
    HookGuard() {
        if (entered()) {
            slot_ = &enter_hook();
        }
    }
    ~HookGuard() {
        if (slot_ != nullptr) {
            leave_hook(*slot_);
        }
    }

private:
    HookSlot* slot_ = nullptr;
};

// HookGuard for hooks whose real call may raise: /EHsc then skips destructors, so the hook closes
// it in __finally.
struct HookCall {
    bool entered;
    HookSlot* slot;
};

extern thread_local bool local_inside_passing_hook;
// For the thread that runs the exit without thread_locals. Read and set only inside a guard, which
// no other thread without them can enter.
extern bool last_thread_inside_passing_hook;

// True inside a hook that try_open_hook opened, so its slot counts a record call.
inline bool& inside_passing_hook() {
    return core::has_thread_locals() ? local_inside_passing_hook : last_thread_inside_passing_hook;
}

inline HookCall open_hook() {
    const bool entered = enter_reentry_guard();
    return {entered, entered ? &enter_hook() : nullptr};
}

// open_hook with try_enter_hook: false, with nothing to close, once another thread is exiting.
// Unlike the hooks in Windows DLLs, the real heap call runs inside it.
inline bool try_open_hook(HookCall& call) {
    call = {enter_reentry_guard(), nullptr};
    if (!call.entered) {
        return true;
    }
    call.slot = try_enter_hook();
    if (call.slot == nullptr) {
        release_reentry_guard();
        return false;
    }
    inside_passing_hook() = true;
    return true;
}

inline void close_hook(const HookCall& call) {
    if (call.entered) {
        leave_hook(*call.slot);
        release_reentry_guard();
    }
}

// For a call that try_open_hook opened.
inline void close_passing_hook(const HookCall& call) {
    if (call.entered) {
        inside_passing_hook() = false;
        leave_record_hook(*call.slot);
        release_reentry_guard();
    }
}

// For a call that ends the process inside a hook, which then never closes.
inline void leave_running_hook() {
    if (!release_reentry_guard()) {
        return;
    }
    if (inside_passing_hook()) {
        inside_passing_hook() = false;
        leave_record_hook(current_hook_slot());
    } else {
        leave_hook(current_hook_slot());
    }
}

}  // namespace mlt::runtime
