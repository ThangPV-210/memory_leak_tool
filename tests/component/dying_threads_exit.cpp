#include <windows.h>

#include <cstdio>
#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

constexpr int run_count = 10;
constexpr DWORD warm_up_ms = 20;
constexpr DWORD child_timeout_ms = 20000;
constexpr ULONGLONG max_exit_ms = 2000;

struct ThreadBuffer {
    void* volatile block = std::malloc(77);
    ~ThreadBuffer() { std::free(block); }
};

thread_local ThreadBuffer thread_buffer;

// Its thread_local buffer is freed under the loader lock.
DWORD WINAPI touch_buffer(void*) { return thread_buffer.block == nullptr ? 1 : 0; }

DWORD WINAPI spawn_threads(void*) {
    for (;;) {
        const HANDLE thread = CreateThread(nullptr, 0, &touch_buffer, nullptr, 0, nullptr);
        if (thread != nullptr) {
            WaitForSingleObject(thread, INFINITE);
            CloseHandle(thread);
        }
    }
}

int run_child(HANDLE main_done) {
    plugin_leak_block();
    CreateThread(nullptr, 0, &spawn_threads, nullptr, 0, nullptr);
    Sleep(warm_up_ms);
    SetEvent(main_done);
    return 0;
}

// Time from the end of the child's main until its process is gone.
ULONGLONG child_exit_ms(const wchar_t* exe_path) {
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    const HANDLE main_done = CreateEventW(&inherited, TRUE, FALSE, nullptr);
    wchar_t command[MAX_PATH + 32];
    swprintf_s(command, L"\"%s\" %llu", exe_path,
               static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(main_done)));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(exe_path, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup,
                        &child)) {
        return child_timeout_ms;
    }
    WaitForSingleObject(main_done, child_timeout_ms);
    const ULONGLONG start = GetTickCount64();
    if (WaitForSingleObject(child.hProcess, child_timeout_ms) != WAIT_OBJECT_0) {
        TerminateProcess(child.hProcess, 1);
    }
    const ULONGLONG elapsed = GetTickCount64() - start;
    DWORD exit_code = 1;
    GetExitCodeProcess(child.hProcess, &exit_code);
    mlt::test::check(exit_code == 0, "the child exits with 0");
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    CloseHandle(main_done);
    return elapsed;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        return run_child(reinterpret_cast<HANDLE>(std::strtoull(argv[1], nullptr, 10)));
    }
    wchar_t exe_path[MAX_PATH];
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    // Each run only sometimes catches a thread that dies during the exit.
    for (int run = 0; run < run_count; ++run) {
        const ULONGLONG exit_ms = child_exit_ms(exe_path);
        std::fprintf(stderr, "exit took %llu ms\n", exit_ms);
        mlt::test::check(exit_ms < max_exit_ms, "exit is not held up by a dying thread");
    }
    return mlt::test::finish();
}
