#pragma once

#include <windows.h>

// The part of a scenario that runs once the exit gate has closed, on a thread and on the exiting
// one. Needs a plugin that makes the exit report wait, or the report comes first.
void run_on_other_thread();
void run_on_exiting_thread();

namespace {

inline HANDLE gate_closed = nullptr;
inline HANDLE thread_done = nullptr;

inline DWORD WINAPI wait_for_gate(void*) {
    WaitForSingleObject(gate_closed, INFINITE);
    run_on_other_thread();
    SetEvent(thread_done);
    return 0;
}

inline void start_late_thread() {
    gate_closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    thread_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &wait_for_gate, nullptr, 0, nullptr);
}

struct LateUser {
    ~LateUser() {
        SetEvent(gate_closed);
        WaitForSingleObject(thread_done, INFINITE);
        run_on_exiting_thread();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUser late_user;

}  // namespace
