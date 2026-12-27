#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "late_user.h"
#include "runtime/record_drop.h"
#include "scenario.h"
#include "unhooked_crt.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr SIZE_T log_bytes = mlt::runtime::late_drop_capacity * sizeof(mlt::core::LateDrop);
constexpr DWORD longest_gate_wait_ms = 10000;
constexpr ULONGLONG longest_call_ms = 5000;
constexpr std::size_t reused_size = 200'000;
constexpr std::size_t array_size = 150'000;
// Between the others, so the heap does not merge them once they are freed.
constexpr std::size_t guard_size = 20'000;

unsigned char* log_memory = nullptr;
void* missed_blocks[16] = {};
char* missed_arrays[16] = {};
char text[array_size] = {};
bool resumes_holder = false;
HANDLE lock_holder = nullptr;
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

// Leaks its block, so the old entry of the address must not drop the new record.
void leak_at_old_address() {
    void* blocks[100] = {};
    bool found = false;
    for (void*& block : blocks) {
        block = std::malloc(reused_size);
        if (std::find(std::begin(missed_blocks), std::end(missed_blocks), block) !=
            std::end(missed_blocks)) {
            block = nullptr;
            found = true;
            break;
        }
    }
    for (void* const block : blocks) {
        std::free(block);
    }
    mlt::test::check(found, "malloc reuses an address");
}

// The old record of the array is still there, but its address belongs to the copy now.
void free_copy_at_old_address() {
    char* copy = nullptr;
    bool found = false;
    for (int count = 0; count < 100 && !found; ++count) {
        copy = mlt::test::unseen_strdup(text);
        found = std::find(std::begin(missed_arrays), std::end(missed_arrays), copy) !=
                std::end(missed_arrays);
    }
    std::free(copy);
    mlt::test::check(found, "_strdup reuses the address of an array");
}

}  // namespace

void run_on_other_thread() {
    for (void* const block : missed_blocks) {
        windows_free(block);
    }
    for (char* const array : missed_arrays) {
        windows_free(array);
    }
    DWORD old_protect = 0;
    VirtualProtect(log_memory, 1, PAGE_READWRITE | PAGE_GUARD, &old_protect);
    lock_holder = CreateThread(nullptr, 0, &apply_log, nullptr, 0, nullptr);
    mlt::test::check(WaitForSingleObject(holder_stopped, longest_gate_wait_ms) == WAIT_OBJECT_0,
                     "a thread stops with the lock of the log");
}

void run_on_exiting_thread() {
    const ULONGLONG start = GetTickCount64();
    for (int count = 0; count < 1000; ++count) {
        std::free(std::malloc(16));
    }
    mlt::test::check(GetTickCount64() - start < longest_call_ms, "malloc and free go on");
    free_copy_at_old_address();
    leak_at_old_address();
    if (resumes_holder) {
        ResumeThread(lock_holder);
        mlt::test::check(WaitForSingleObject(lock_holder, longest_gate_wait_ms) == WAIT_OBJECT_0,
                         "the resumed thread finishes");
        std::fprintf(stderr, "resumed\n");
    }
    mlt_report();
}

// With an argument the suspended thread runs on before the report.
int main(int argument_count, char**) {
    resumes_holder = argument_count > 1;
    plugin_leak_block();
    for (void*& block : missed_blocks) {
        block = std::malloc(reused_size);
        mlt::test::keep(std::malloc(guard_size));
    }
    for (char*& array : missed_arrays) {
        array = new char[array_size];
        mlt::test::keep(std::malloc(guard_size));
    }
    std::memset(text, 'a', array_size - 1);
    log_memory = find_log();
    holder_stopped = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    AddVectoredExceptionHandler(1, &stop_reader);
    start_late_thread();
    return mlt::test::finish();
}
