#include <windows.h>

#include <winternl.h>

#include <cstdlib>
#include <cstring>

#ifdef NO_EXIT_OBJECT
// Without the pragmas of mlt.h the exe imports mlt.dll but does not link the exit object.
#define MLT_BUILDING_DLL
#endif
#include "lock_holder.h"
#include "scenario.h"
#include "windows_plugin.h"

#ifndef NO_USER_DLL
extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();
#endif
extern "C" __declspec(dllimport) LONG NTAPI LdrLockLoaderLock(ULONG flags, ULONG* state,
                                                              ULONG_PTR* cookie);
extern "C" __declspec(dllimport) LONG NTAPI LdrUnlockLoaderLock(ULONG flags, ULONG_PTR cookie);
extern "C" __declspec(dllimport) LONG NTAPI LdrGetProcedureAddress(HMODULE module,
                                                                   ANSI_STRING* name, ULONG ordinal,
                                                                   void** address);

namespace {

// Enough blocks to reach every registry shard.
constexpr int block_count = 8192;
constexpr ULONGLONG longest_use_ms = 5000;
constexpr int exit_code = 0;
void* blocks[block_count] = {};
const char* use = "";
const char* place = "";
bool resumes_holder = false;

bool is_same(const char* left, const char* right) { return std::strcmp(left, right) == 0; }

// Every block goes through mlt, so one of them needs the lock that the suspended thread holds.
void use_mlt() {
    if (is_same(use, "report")) {
        mlt_report();
        return;
    }
    // The suspended thread holds the lock of the heap table as well.
    if (is_same(use, "heap")) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        mlt::test::check(HeapAlloc(heap, 0, 16) != nullptr, "HeapAlloc works");
        mlt::test::check(HeapDestroy(heap) != FALSE, "HeapDestroy works");
        return;
    }
    for (void*& block : blocks) {
        if (is_same(use, "malloc")) {
            block = std::malloc(48);
            std::memset(block, 1, 48);
        } else if (is_same(use, "free")) {
            std::free(block);
        } else {
            windows_free(block);
        }
    }
}

// ExitProcess needs the loader lock, so its owner must not wait for good either.
DWORD WINAPI use_mlt_under_loader_lock(void*) {
    ULONG_PTR cookie = 0;
    LdrLockLoaderLock(0, nullptr, &cookie);
    use_mlt();
    LdrUnlockLoaderLock(0, cookie);
    return 0;
}

// HeapDestroy sweeps every shard, so this thread holds a shard lock most of the time. One that only
// allocates is rarely caught past the exit gate.
DWORD WINAPI churn_heaps(void*) {
    SetEvent(mlt::test::worker_started);
    for (;;) {
        const HANDLE heap = HeapCreate(0, 0, 0);
        HeapAlloc(heap, 0, 16);
        HeapDestroy(heap);
        ++mlt::test::worker_rounds;
    }
}

void catch_lock_holder() {
    mlt::test::check(mlt::test::suspend_lock_holder(), "a thread caught holding the mlt lock");
}

void use_mlt_late() {
    catch_lock_holder();
    const ULONGLONG start = GetTickCount64();
    if (is_same(place, "loader_lock")) {
        WaitForSingleObject(
            CreateThread(nullptr, 0, &use_mlt_under_loader_lock, nullptr, 0, nullptr), INFINITE);
    } else {
        use_mlt();
    }
    // One wait for the whole exit, not one for each call.
    mlt::test::check(GetTickCount64() - start < longest_use_ms, "one wait for the lock");
    if (resumes_holder) {
        mlt::test::let_worker_run();
        mlt::test::park_lock_workers();
    }
    mlt::test::finish();
}

void run_at_exit() {
    if (is_same(place, "atexit")) {
        use_mlt_late();
    }
}

// Runs before the exit gate closes, and before the exit report.
void run_before_gate() {
    if (is_same(place, "early_atexit")) {
        catch_lock_holder();
    } else {
        const ULONGLONG start = GetTickCount64();
        use_mlt();
        mlt::test::check(GetTickCount64() - start < longest_use_ms, "no wait for the lock");
    }
    mlt::test::finish();
}

// Built before the mlt lifetime object, so both run past the exit gate with the threads alive.
struct LateUser {
    LateUser() { std::atexit(&run_at_exit); }
    ~LateUser() {
        if (is_same(place, "destructor") || is_same(place, "loader_lock")) {
            use_mlt_late();
        }
        // mlt has given up long before and closes no gate then.
        if (is_same(place, "return") && is_same(use, "heap")) {
            use_mlt();
            std::fprintf(stderr, "heap destroyed\n");
        }
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUser late_user;

// mlt does not see this call, so it loads no symbols and prints without them.
void exit_unhooked() {
    ANSI_STRING name{};
    RtlInitAnsiString(&name, "exit");
#ifdef _DEBUG
    const HMODULE crt = GetModuleHandleW(L"ucrtbased.dll");
#else
    const HMODULE crt = GetModuleHandleW(L"ucrtbase.dll");
#endif
    void* address = nullptr;
    LdrGetProcedureAddress(crt, &name, 0, &address);
    reinterpret_cast<void (*)(int)>(address)(exit_code);
}

}  // namespace

// Usage: shard|depot destructor|atexit|loader_lock|return|early_atexit|unhooked_exit
// malloc|free|windows_free|report|heap [resume]
int main(int argc, char** argv) {
    if (argc < 4) {
        return 1;
    }
    mlt::test::want_shard_lock = is_same(argv[1], "shard");
    use = argv[3];
    resumes_holder = argc > 4;
#ifndef NO_USER_DLL
    plugin_keep_block();
    plugin_leak_block();
#endif
    mlt::test::keep(std::malloc(24));
    if (!is_same(use, "malloc")) {
        for (void*& block : blocks) {
            block = std::malloc(48);
        }
    }
    mlt::test::start_lock_workers(mlt::test::want_shard_lock ? &churn_heaps
                                                             : &mlt::test::churn_blocks);
    place = argv[2];
    if (is_same(place, "return") || is_same(place, "early_atexit")) {
        std::atexit(&run_before_gate);
    }
    if (is_same(place, "return")) {
        catch_lock_holder();
    }
    if (is_same(place, "unhooked_exit")) {
        catch_lock_holder();
        mlt::test::finish();
        exit_unhooked();
    }
    return exit_code;
}
