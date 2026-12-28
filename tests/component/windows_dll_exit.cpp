#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <cstring>

#include "scenario.h"
#include "unhooked_crt.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr int churn_thread_count = 4;
constexpr std::size_t array_size = 200'000;
constexpr int max_copy_count = 100;
// The gate would hold a thread for 2 seconds.
constexpr ULONGLONG max_lock_wait_ms = 500;

SRWLOCK user_lock = SRWLOCK_INIT;
HANDLE lock_taken = nullptr;
HANDLE churn_started = nullptr;
HANDLE gate_closed = nullptr;
HANDLE array_freed = nullptr;
std::atomic<bool> stop_requested{false};
std::atomic<int> started_count{0};
char* array_block = nullptr;
void* last_block = nullptr;
char text[array_size] = {};

DWORD WINAPI churn_under_lock(void*) {
    AcquireSRWLockExclusive(&user_lock);
    SetEvent(lock_taken);
    while (!stop_requested) {
        windows_free(windows_malloc(16));
    }
    ReleaseSRWLockExclusive(&user_lock);
    return 0;
}

// Killed at any point. Its own heap keeps the debug CRT from losing the exit report.
DWORD WINAPI churn(void* heap) {
    if (++started_count == churn_thread_count) {
        SetEvent(churn_started);
    }
    for (;;) {
        windows_heap_free(heap, windows_heap_alloc(heap, 16));
    }
}

DWORD WINAPI free_array_past_gate(void*) {
    WaitForSingleObject(gate_closed, INFINITE);
    windows_free(array_block);
    SetEvent(array_freed);
    return 0;
}

// Destroyed after the exit gate closed, with the threads still alive.
struct LateUser {
    ~LateUser() {
        const ULONGLONG start = GetTickCount64();
        stop_requested = true;
        AcquireSRWLockExclusive(&user_lock);
        ReleaseSRWLockExclusive(&user_lock);
        mlt::test::check(GetTickCount64() - start < max_lock_wait_ms,
                         "no thread is held inside a Windows DLL");

        SetEvent(gate_closed);
        WaitForSingleObject(array_freed, INFINITE);
        // The churn may have filled the log, so the record of the array may still be there.
        char* copy = nullptr;
        for (int count = 0; count < max_copy_count && copy != array_block; ++count) {
            copy = mlt::test::unseen_strdup(text);
        }
        mlt::test::check(copy == array_block, "_strdup reuses the address of the array");
        std::free(copy);
        // The exiting thread itself still drops records.
        windows_free(last_block);
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUser late_user;

}  // namespace

int main() {
    plugin_leak_block();
    mlt::test::keep(std::malloc(24));
    last_block = std::malloc(72);
    array_block = new char[array_size];
    std::memset(text, 'a', array_size - 1);
    lock_taken = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    churn_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    gate_closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    array_freed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CreateThread(nullptr, 0, &churn_under_lock, nullptr, 0, nullptr);
    CreateThread(nullptr, 0, &free_array_past_gate, nullptr, 0, nullptr);
    for (int index = 0; index < churn_thread_count; ++index) {
        CreateThread(nullptr, 0, &churn, HeapCreate(0, 0, 0), 0, nullptr);
    }
    WaitForSingleObject(lock_taken, INFINITE);
    // The CRT data of a thread that starts late could take the place of the freed array.
    WaitForSingleObject(churn_started, INFINITE);
    return mlt::test::finish();
}
