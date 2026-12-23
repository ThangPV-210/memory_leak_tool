#include <windows.h>

#include <cstdlib>

#include "late_user.h"
#include "runtime/record_drop.h"
#include "scenario.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr SIZE_T log_bytes = mlt::runtime::late_drop_capacity * sizeof(mlt::core::LateDrop);
constexpr DWORD longest_gate_wait_ms = 10000;
constexpr ULONGLONG longest_call_ms = 5000;

unsigned char* log_memory = nullptr;
void* missed_block = nullptr;
HANDLE holder_stopped = nullptr;

unsigned char* find_log() {
    unsigned char* found = nullptr;
    int count = 0;
    MEMORY_BASIC_INFORMATION region{};
    for (unsigned char* address = nullptr; VirtualQuery(address, &region, sizeof(region)) != 0;
         address = static_cast<unsigned char*>(region.BaseAddress) + region.RegionSize) {
        if (region.BaseAddress == region.AllocationBase && region.RegionSize == log_bytes &&
            region.Type == MEM_PRIVATE && region.Protect == PAGE_READWRITE) {
            found = static_cast<unsigned char*>(region.BaseAddress);
            ++count;
        }
    }
    mlt::test::check(count == 1, "the log is found");
    return found;
}

// mlt reads the first entry right after it takes the lock of the log.
LONG CALLBACK stop_reader(EXCEPTION_POINTERS* exception) {
    if (exception->ExceptionRecord->ExceptionCode != STATUS_GUARD_PAGE_VIOLATION ||
        exception->ExceptionRecord->ExceptionInformation[1] !=
            reinterpret_cast<ULONG_PTR>(log_memory)) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    SetEvent(holder_stopped);
    SuspendThread(GetCurrentThread());
    return EXCEPTION_CONTINUE_EXECUTION;
}

DWORD WINAPI apply_log(void*) {
    std::free(std::malloc(16));
    return 0;
}

}  // namespace

void run_on_other_thread() {
    windows_free(missed_block);
    DWORD old_protect = 0;
    VirtualProtect(log_memory, 1, PAGE_READWRITE | PAGE_GUARD, &old_protect);
    CreateThread(nullptr, 0, &apply_log, nullptr, 0, nullptr);
    mlt::test::check(WaitForSingleObject(holder_stopped, longest_gate_wait_ms) == WAIT_OBJECT_0,
                     "a thread stops with the lock of the log");
}

void run_on_exiting_thread() {
    const ULONGLONG start = GetTickCount64();
    for (int count = 0; count < 1000; ++count) {
        std::free(std::malloc(16));
    }
    mlt::test::check(GetTickCount64() - start < longest_call_ms, "malloc and free go on");
    mlt_report();
}

int main() {
    plugin_leak_block();
    missed_block = std::malloc(24);
    log_memory = find_log();
    holder_stopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    AddVectoredExceptionHandler(1, &stop_reader);
    start_late_thread();
    return mlt::test::finish();
}
