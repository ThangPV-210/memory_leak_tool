#include <windows.h>

#include <atomic>
#include <cstdlib>

#include "dll_main_plugin.h"
#include "lock_holder.h"
#include "scenario.h"
#include "windows_plugin.h"

namespace {

constexpr ULONGLONG search_ms = 3000;

DWORD main_thread_id = 0;
HANDLE holds_loader_lock = nullptr;
HANDLE is_ending = nullptr;
HANDLE worker_parked = nullptr;
std::atomic<bool> should_park{false};

DWORD WINAPI churn_in_windows_dll(void*) {
    SetEvent(mlt::test::worker_started);
    while (!should_park) {
        // Not tracked, but the free takes a registry lock all the same.
        windows_free(windows_malloc(16));
        ++mlt::test::worker_rounds;
    }
    SetEvent(worker_parked);
    Sleep(INFINITE);
    return 0;
}

// True once the main thread is inside the real ExitProcess, which waits for the loader lock.
bool main_waits_in_exit_process(HANDLE main_thread) {
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    DWORD64 image_base = 0;
    const auto exit_address =
        reinterpret_cast<DWORD64>(GetProcAddress(ntdll, "RtlExitUserProcess"));
    const RUNTIME_FUNCTION* const exit_function =
        RtlLookupFunctionEntry(exit_address, &image_base, nullptr);
    SuspendThread(main_thread);
    CONTEXT context{};
    context.ContextFlags = CONTEXT_FULL;
    GetThreadContext(main_thread, &context);
    bool found = false;
    while (!found && context.Rip != 0) {
        RUNTIME_FUNCTION* const function =
            RtlLookupFunctionEntry(context.Rip, &image_base, nullptr);
        found = function != nullptr && function == exit_function;
        if (function == nullptr) {
            context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
            context.Rsp += sizeof(DWORD64);
            continue;
        }
        void* handler_data = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, context.Rip, function, &context,
                         &handler_data, &frame, nullptr);
    }
    ResumeThread(main_thread);
    return found;
}

// Runs in DllMain, so ExitProcess waits. Then tries to stop the worker inside a registry lock,
// which only works while the hooks of Windows DLLs still take one.
void stop_worker_during_exit() {
    SetEvent(holds_loader_lock);
    WaitForSingleObject(is_ending, INFINITE);
    const HANDLE main_thread = OpenThread(THREAD_ALL_ACCESS, FALSE, main_thread_id);
    while (!main_waits_in_exit_process(main_thread)) {
        Sleep(1);
    }
    if (!mlt::test::suspend_lock_holder(search_ms)) {
        // Killed inside the CRT, the worker could cost the report for another reason.
        should_park = true;
        WaitForSingleObject(worker_parked, INFINITE);
    }
}

}  // namespace

int main() {
    main_thread_id = GetCurrentThreadId();
    mlt::test::want_shard_lock = true;
    mlt::test::keep(std::malloc(24));
    holds_loader_lock = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    is_ending = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    worker_parked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    mlt::test::load_dll_main_plugin();
    mlt::test::on_plugin_unload(&stop_worker_during_exit);
    mlt::test::start_lock_workers(&churn_in_windows_dll);
    mlt::test::start_thread(&mlt::test::unload_plugin_and_stay);
    WaitForSingleObject(holds_loader_lock, INFINITE);
    mlt::test::finish();
    SetEvent(is_ending);
    ExitProcess(0);
}
