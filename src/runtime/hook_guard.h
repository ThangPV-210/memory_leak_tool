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

}  // namespace mlt::runtime
