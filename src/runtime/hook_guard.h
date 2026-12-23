#pragma once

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

inline HookCall open_hook() {
    const bool entered = enter_reentry_guard();
    return {entered, entered ? &enter_hook() : nullptr};
}

// open_hook with try_enter_hook: false, with nothing to close, once another thread is exiting.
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
    return true;
}

inline void close_hook(const HookCall& call) {
    if (call.entered) {
        leave_hook(*call.slot);
        release_reentry_guard();
    }
}

}  // namespace mlt::runtime
