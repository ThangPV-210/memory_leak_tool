#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "end_process.h"
#include "leak_paths.h"
#include "raw_export.h"
#ifndef LATE_MLT
#include <mlt/mlt.h>
#endif

extern "C" __declspec(dllimport) void plugin_prepare(CRITICAL_SECTION* lock, HANDLE child);
extern "C" __declspec(dllimport) void plugin_allocate();
extern "C" __declspec(dllimport) void plugin_watch_code(const unsigned char* code);
extern "C" __declspec(dllimport) void plugin_end_process(UINT exit_code);
extern "C" __declspec(dllimport) bool plugin_has_detached();

namespace {

constexpr int exit_code = 7;
#ifdef _DEBUG
constexpr const wchar_t* crt_name = L"ucrtbased.dll";
#else
constexpr const wchar_t* crt_name = L"ucrtbase.dll";
#endif

CRITICAL_SECTION lock;
HANDLE lock_held = nullptr;
void* volatile kept_block = nullptr;

struct ExitInThreadLocal {
    bool enabled = false;
    ~ExitInThreadLocal() {
        if (enabled) {
            enabled = false;
            std::exit(exit_code);
        }
    }
};
thread_local ExitInThreadLocal exit_in_thread_local;

// Built before the mlt lifetime object, so destroyed once the exit trap is set, but before Windows
// starts to end the process.
struct EndBeforeExitProcess {
    bool enabled = false;
    ~EndBeforeExitProcess() {
        if (enabled) {
            // The status Windows uses for an orphaned lock.
            TerminateProcess(GetCurrentProcess(), 0xC000004B);
        }
    }
};
#pragma warning(disable : 4074)
#pragma init_seg(compiler)
EndBeforeExitProcess end_before_exit_process;

// ExitProcess kills this thread, so nobody releases the lock.
DWORD WINAPI hold_lock(void*) {
    EnterCriticalSection(&lock);
    SetEvent(lock_held);
    Sleep(INFINITE);
    return 0;
}

// Once the process ends, mlt allocates only to format the late report.
void* WINAPI wait_in_heap_alloc(HANDLE heap, DWORD flags, SIZE_T size) {
    if (plugin_has_detached()) {
        EnterCriticalSection(&lock);
    }
    return HeapAlloc(heap, flags, size);
}

void replace_heap_alloc_of_mlt() {
    auto* const base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"mlt.dll"));
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& table =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    void* const original = mlt::test::raw_export<void*>(L"kernel32.dll", "HeapAlloc");
    auto** const slots = reinterpret_cast<void**>(base + table.VirtualAddress);
    for (DWORD index = 0; index < table.Size / sizeof(void*); ++index) {
        if (slots[index] == original) {
            DWORD protection = 0;
            VirtualProtect(&slots[index], sizeof(void*), PAGE_READWRITE, &protection);
            slots[index] = reinterpret_cast<void*>(&wait_in_heap_alloc);
            VirtualProtect(&slots[index], sizeof(void*), protection, &protection);
        }
    }
}

// Changes only the padding after the last instruction, so the function still works.
void change_terminate_code() {
    constexpr std::size_t padding_offset = 24;
    constexpr std::size_t changed_size = 4;
    constexpr unsigned char breakpoint = 0xCC;
    auto* const code = reinterpret_cast<unsigned char*>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTerminateProcess"));
    DWORD protection = 0;
    VirtualProtect(code + padding_offset, changed_size, PAGE_EXECUTE_READWRITE, &protection);
    std::memset(code + padding_offset, breakpoint, changed_size);
    VirtualProtect(code + padding_offset, changed_size, protection, &protection);
    plugin_watch_code(code);
}

HANDLE start_child() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    CreateProcessW(path, nullptr, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr,
                   &startup, &child);
    return child.hProcess;
}

void load_mlt() {
#ifdef LATE_MLT
    const HMODULE mlt = LoadLibraryW(L"mlt.dll");
    for (int count = 0; count < 3; ++count) {
        FreeLibrary(mlt);
    }
#else
    mlt_version();
#endif
}

// Ends the process through a function that GetProcAddress returned.
void end_process_looked_up(const char* name) {
    constexpr const wchar_t* module_names[] = {crt_name, L"kernel32.dll", L"ntdll.dll"};
    for (const wchar_t* module_name : module_names) {
        const FARPROC end = GetProcAddress(GetModuleHandleW(module_name), name);
        if (end != nullptr) {
            reinterpret_cast<void (*)(int)>(end)(exit_code);
        }
    }
}

void end_process_in_late_dll(const char* name) {
    const FARPROC end = GetProcAddress(LoadLibraryW(L"late_exit_plugin.dll"), "late_end_process");
    reinterpret_cast<void (*)(const char*, int)>(end)(name, exit_code);
}

}  // namespace

// Usage: END [looked_up] [late_dll] [no_lock] [child] [in_report] [changed_code] [many_leaks]
// [self_end] [no_leak]. END is a way to end the process.
int main(int argc, char** argv) {
    const auto has_argument = [&](const char* name) {
        for (int index = 1; index < argc; ++index) {
            if (std::strcmp(argv[index], name) == 0) {
                return true;
            }
        }
        return false;
    };
    load_mlt();
    InitializeCriticalSection(&lock);
    lock_held = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, &hold_lock, nullptr, 0, nullptr));
    WaitForSingleObject(lock_held, INFINITE);
    plugin_prepare(has_argument("no_lock") ? nullptr : &lock,
                   has_argument("child") ? start_child() : nullptr);
    if (!has_argument("no_leak")) {
        plugin_allocate();
        kept_block = std::malloc(24);
    }
    if (has_argument("many_leaks")) {
        mlt::test::leak_at_every_path();
    }
    end_before_exit_process.enabled = has_argument("self_end");
    if (has_argument("in_report")) {
        replace_heap_alloc_of_mlt();
    }
    if (has_argument("changed_code")) {
        change_terminate_code();
    }
    std::fprintf(stderr, "SCENARIO OK\n");
    exit_in_thread_local.enabled = has_argument("thread_local");
    const char* const end = argc > 1 ? argv[1] : "";
    if (has_argument("looked_up")) {
        end_process_looked_up(end);
    } else if (has_argument("late_dll")) {
        end_process_in_late_dll(end);
    } else if (has_argument("unhooked_exit")) {
        mlt::test::raw_export<void (*)(int)>(crt_name, "exit")(exit_code);
    } else if (has_argument("unhooked__exit")) {
        mlt::test::raw_export<void (*)(int)>(crt_name, "_exit")(exit_code);
    } else if (has_argument("late_crt")) {
        // A release program only gets the debug CRT here.
        if (GetModuleHandleW(L"ucrtbased.dll") != nullptr) {
            std::fprintf(stderr, "SCENARIO FAIL: the CRT must load late\n");
        }
        LoadLibraryW(L"ucrtbased.dll");
        mlt::test::raw_export<void (*)(int)>(L"ucrtbased.dll", "_exit")(exit_code);
    } else if (has_argument("plugin")) {
        plugin_end_process(exit_code);
    } else {
        mlt::test::end_process(end, exit_code);
    }
    return exit_code;
}
