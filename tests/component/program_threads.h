#pragma once

#include <windows.h>

#include <winternl.h>

#include <tlhelp32.h>

#include "run_again.h"

namespace mlt::test {

// The module of the function that the thread started with.
inline void* start_module(HANDLE thread) {
    using QueryThreadFn = NTSTATUS(NTAPI*)(HANDLE, THREADINFOCLASS, void*, ULONG, ULONG*);
    constexpr auto start_address_class = static_cast<THREADINFOCLASS>(9);
    static const auto query_thread = reinterpret_cast<QueryThreadFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
    void* start_address = nullptr;
    query_thread(thread, start_address_class, &start_address, sizeof(start_address), nullptr);
    void* module = nullptr;
    RtlPcToFileHeader(start_address, &module);
    return module;
}

// Visits every other thread of the program that started in this module.
template <class Visitor>
void visit_threads_of(const wchar_t* module_name, Visitor visit) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL found = Thread32First(snapshot, &entry); found;
         found = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId() ||
            entry.th32ThreadID == GetCurrentThreadId()) {
            continue;
        }
        const HANDLE thread = OpenThread(THREAD_ALL_ACCESS, FALSE, entry.th32ThreadID);
        if (thread == nullptr) {
            continue;
        }
        if (start_module(thread) == GetModuleHandleW(module_name)) {
            visit(thread);
        }
        CloseHandle(thread);
    }
    CloseHandle(snapshot);
}

// Windows loads DLLs with threads of its own. They may stay for up to a minute more and keep the
// program alive after its last own thread, with or without mlt.
inline void wait_for_windows_threads() {
    visit_threads_of(L"ntdll.dll", [](HANDLE thread) { WaitForSingleObject(thread, INFINITE); });
}

// The faster way for a program that seldom has one: watch_host then runs it again.
inline void give_up_with_windows_threads() {
    visit_threads_of(L"ntdll.dll",
                     [](HANDLE) { TerminateProcess(GetCurrentProcess(), run_again_exit_code); });
}

}  // namespace mlt::test
