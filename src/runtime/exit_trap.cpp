#include "runtime/exit_trap.h"

#include <windows.h>

#include <atomic>

#include "runtime/registry.h"

extern "C" {
const void* mlt_terminate_body = nullptr;
void mlt_terminate_relay();
LONG NTAPI mlt_terminate_process(HANDLE process, LONG status);
}

namespace mlt::runtime {

namespace {

StubPatch terminate_patch;
std::atomic<void (*)()> trap_handler{nullptr};

}  // namespace

void prepare_exit_trap() {
    auto* const stub = reinterpret_cast<unsigned char*>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTerminateProcess"));
    if (stub != nullptr) {
        mlt_terminate_body = stub_body(stub);
    }
    terminate_patch.prepare(stub, reinterpret_cast<const void*>(&mlt_terminate_relay));
}

PatchState set_exit_trap(void (*handler)()) {
    trap_handler = handler;
    return terminate_patch.apply();
}

}  // namespace mlt::runtime

extern "C" LONG NTAPI mlt_on_orphaned_lock(HANDLE process, LONG status) {
    // Cleared first, so a second hit inside the handler goes straight through.
    if (mlt::runtime::process_is_exiting()) {
        void (*const handler)() = mlt::runtime::trap_handler.exchange(nullptr);
        if (handler != nullptr) {
            handler();
        }
    }
    return mlt_terminate_process(process, status);
}
