#include <windows.h>

#include <winternl.h>

#include <atomic>
#include <cstdlib>

#include "scenario.h"

// Threads that Windows starts without thread_locals allocate and free while main does too.
namespace {

constexpr int thread_count = 4;
constexpr int round_count = 20'000;
std::atomic<int> threads_with_locals{0};

DWORD WINAPI allocate_and_free(void*) {
    constexpr unsigned long tls_pointer_offset = 0x58;
    threads_with_locals += __readgsqword(tls_pointer_offset) != 0 ? 1 : 0;
    for (int round = 0; round < round_count; ++round) {
        void* volatile block = std::malloc(77);
        std::free(block);
    }
    return 0;
}

DWORD WINAPI free_block(void* block) {
    std::free(block);
    return 0;
}

DWORD WINAPI leak_block(void*) {
    mlt::test::keep(std::malloc(60));
    return 0;
}

HANDLE start_without_locals(LPTHREAD_START_ROUTINE function, void* argument) {
    using CreateThreadExFn =
        NTSTATUS(NTAPI*)(HANDLE*, ACCESS_MASK, void*, HANDLE, LPTHREAD_START_ROUTINE, void*, ULONG,
                         SIZE_T, SIZE_T, SIZE_T, void*);
    constexpr ULONG skip_thread_attach = 0x2;
    static const auto create_thread = reinterpret_cast<CreateThreadExFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateThreadEx"));
    HANDLE thread = nullptr;
    create_thread(&thread, THREAD_ALL_ACCESS, nullptr, GetCurrentProcess(), function, argument,
                  skip_thread_attach, 0, 0, 0, nullptr);
    return thread;
}

}  // namespace

int main() {
    HANDLE threads[thread_count] = {};
    for (HANDLE& thread : threads) {
        thread = start_without_locals(&allocate_and_free, nullptr);
    }
    allocate_and_free(nullptr);
    for (const HANDLE thread : threads) {
        DWORD exit_code = 1;
        WaitForSingleObject(thread, INFINITE);
        GetExitCodeThread(thread, &exit_code);
        mlt::test::check(exit_code == 0, "the thread ended by itself");
    }
    mlt::test::check(threads_with_locals == 1, "only main has thread_locals");
    mlt::test::keep(std::malloc(24));
    WaitForSingleObject(start_without_locals(&leak_block, nullptr), INFINITE);
    // A free on such a thread still takes the block out of the report.
    WaitForSingleObject(start_without_locals(&free_block, std::malloc(50)), INFINITE);
    return mlt::test::finish();
}
