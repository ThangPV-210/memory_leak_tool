#include <windows.h>

#include <winternl.h>

#include <tlhelp32.h>

#include <cstdlib>
#include <cstring>

#include "lock_holder.h"
#include "scenario.h"

// Usage: MODE [MILLISECONDS]. A program for watch_host.
namespace {

constexpr DWORD growth_pause_ms = 10;

__declspec(noinline) void leak_block() { mlt::test::keep(std::malloc(32)); }

void grow_for(ULONGLONG duration_ms) {
    const ULONGLONG end = GetTickCount64() + duration_ms;
    while (GetTickCount64() < end) {
        leak_block();
        Sleep(growth_pause_ms);
    }
}

// Threads whose start address lies in mlt.dll.
int mlt_thread_count() {
    using QueryThreadFn = NTSTATUS(NTAPI*)(HANDLE, THREADINFOCLASS, void*, ULONG, ULONG*);
    constexpr auto start_address_class = static_cast<THREADINFOCLASS>(9);
    const auto query_thread = reinterpret_cast<QueryThreadFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 entry{};
    entry.dwSize = sizeof(entry);
    int count = 0;
    for (BOOL found = Thread32First(snapshot, &entry); found;
         found = Thread32Next(snapshot, &entry)) {
        if (entry.th32OwnerProcessID != GetCurrentProcessId()) {
            continue;
        }
        const HANDLE thread = OpenThread(THREAD_QUERY_INFORMATION, FALSE, entry.th32ThreadID);
        void* start_address = nullptr;
        query_thread(thread, start_address_class, &start_address, sizeof(start_address), nullptr);
        CloseHandle(thread);
        void* module = nullptr;
        if (RtlPcToFileHeader(start_address, &module) != nullptr &&
            module == GetModuleHandleW(L"mlt.dll")) {
            ++count;
        }
    }
    CloseHandle(snapshot);
    return count;
}

// Allocates nothing meanwhile, since a malloc could wait for the same lock.
void hold_a_shard_lock(ULONGLONG duration_ms) {
    mlt::test::want_shard_lock = true;
    mlt::test::start_lock_workers();
    mlt::test::check(mlt::test::suspend_lock_holder(), "worker caught holding the mlt lock");
    Sleep(static_cast<DWORD>(duration_ms));
    ResumeThread(mlt::test::worker);
}

}  // namespace

int main(int argc, char** argv) {
    const char* const mode = argc > 1 ? argv[1] : "";
    const ULONGLONG duration_ms = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 0;
    if (std::strcmp(mode, "grow") == 0) {
        mlt::test::check(mlt_thread_count() == 1, "one mlt thread");
        grow_for(duration_ms);
    } else if (std::strcmp(mode, "unwatched") == 0) {
        mlt::test::check(mlt_thread_count() == 0, "no mlt thread");
        leak_block();
    } else if (std::strcmp(mode, "locked_shard") == 0) {
        hold_a_shard_lock(duration_ms);
        // The exit with running workers is not the subject here.
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(mlt::test::finish()));
    }
    return mlt::test::finish();
}
