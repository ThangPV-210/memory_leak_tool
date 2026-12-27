#include <windows.h>

#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"

#ifdef USER_DLL
extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();
#endif

// main leaves with ExitThread, and the last thread ends just after another one. Windows then frees
// its thread_locals before it finds out that the process has to exit on this thread.
namespace {

constexpr LONG last_thread_exit_code = 7;

template <class Function>
Function ntdll_function(const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), name));
}

// Makes the calls of RtlExitUserThread in that case. Two threads that really end together show it
// only in some runs, and a thread that Windows loads DLLs with may outlive both.
void end_as_last_thread() {
    ntdll_function<void(NTAPI*)()>("LdrShutdownThread")();
    ntdll_function<void(NTAPI*)(LONG)>("RtlExitUserProcess")(last_thread_exit_code);
}

// With new mode 1 the CRT runs this inside its malloc, so the thread ends inside the malloc hook.
int end_in_new_handler(std::size_t) {
    end_as_last_thread();
    return 0;
}

bool ends_in_hook = false;

DWORD WINAPI run_last_thread(void* main_thread) {
    WaitForSingleObject(main_thread, INFINITE);
#ifdef USER_DLL
    plugin_keep_block();
    plugin_leak_block();
#endif
    mlt::test::keep(std::malloc(24));
    mlt::test::finish();
    if (ends_in_hook) {
        _set_new_mode(1);
        _set_new_handler(&end_in_new_handler);
        mlt::test::keep(std::malloc(SIZE_MAX / 2));
    }
    end_as_last_thread();
    return 1;
}

}  // namespace

// Usage: [in_hook]
int main(int argc, char** argv) {
    ends_in_hook = argc > 1 && std::strcmp(argv[1], "in_hook") == 0;
    HANDLE main_thread = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &main_thread, 0,
                    FALSE, DUPLICATE_SAME_ACCESS);
    CloseHandle(CreateThread(nullptr, 0, &run_last_thread, main_thread, 0, nullptr));
    ExitThread(3);
}
