#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

#ifdef NO_EXIT_OBJECT
// Without the pragmas of mlt.h the exe imports mlt.dll but does not link the exit object.
#define MLT_BUILDING_DLL
#pragma comment(linker, "/include:__imp_mlt_report")
#endif
#include "lock_holder.h"
#include "scenario.h"
#include "windows_plugin.h"

namespace {

using ExitUserProcessFn = void(NTAPI*)(NTSTATUS status);

constexpr ULONGLONG search_ms = 3000;

ExitUserProcessFn exit_user_process = nullptr;
HANDLE worker_parked = nullptr;
std::atomic<bool> should_park{false};

// A static CRT calls HeapFree itself, so /MT needs no Windows DLL.
void churn() {
#ifdef _DLL
    windows_free(windows_malloc(16));
#else
    void* volatile block = std::malloc(16);
    std::free(block);
#endif
}

DWORD WINAPI keep_churning(void*) {
    SetEvent(mlt::test::worker_started);
    while (!should_park) {
        // Not tracked, but the free takes a registry lock all the same.
        churn();
        ++mlt::test::worker_rounds;
    }
    SetEvent(worker_parked);
    Sleep(INFINITE);
    return 0;
}

// Runs right before Windows kills the other threads. Tries to stop the worker inside a registry
// lock, which only works while those hooks still take one.
void NTAPI stop_worker_and_exit(NTSTATUS status) {
    if (!mlt::test::suspend_lock_holder(search_ms)) {
        // Killed inside the CRT, the worker could cost the report for another reason.
        should_park = true;
        WaitForSingleObject(worker_parked, INFINITE);
    }
    exit_user_process(status);
}

// ExitProcess calls ntdll through this import.
bool replace_exit_import(const wchar_t* module_name) {
    auto* const base = reinterpret_cast<unsigned char*>(GetModuleHandleW(module_name));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& table =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    auto** const slots = reinterpret_cast<void**>(base + table.VirtualAddress);
    for (DWORD index = 0; index < table.Size / sizeof(void*); ++index) {
        if (slots[index] == reinterpret_cast<void*>(exit_user_process)) {
            DWORD protection = 0;
            VirtualProtect(&slots[index], sizeof(void*), PAGE_READWRITE, &protection);
            slots[index] = reinterpret_cast<void*>(&stop_worker_and_exit);
            VirtualProtect(&slots[index], sizeof(void*), protection, &protection);
            return true;
        }
    }
    return false;
}

}  // namespace

// Usage: return, exit, or nothing for ExitProcess.
int main(int argc, char** argv) {
    mlt::test::want_shard_lock = true;
    mlt::test::keep(std::malloc(24));
    worker_parked = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    exit_user_process = reinterpret_cast<ExitUserProcessFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlExitUserProcess"));
    mlt::test::check(replace_exit_import(L"kernel32.dll"), "ExitProcess import of kernel32");
    mlt::test::check(replace_exit_import(L"kernelbase.dll"), "ExitProcess import of kernelbase");
    mlt::test::start_lock_workers(&keep_churning);
    mlt::test::finish();
    const char* const end = argc > 1 ? argv[1] : "ExitProcess";
    if (std::strcmp(end, "return") == 0) {
        return 0;
    }
    if (std::strcmp(end, "exit") == 0) {
        std::exit(0);
    }
    ExitProcess(0);
}
