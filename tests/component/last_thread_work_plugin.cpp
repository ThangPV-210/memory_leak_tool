#include <windows.h>

#include <new.h>

#include <cstdint>
#include <cstdlib>

// Works with the heap while the last thread, which has no thread_locals, runs the exit.
namespace {

void* volatile kept_block = nullptr;

int allocate_in_new_handler(std::size_t) {
    _set_new_handler(nullptr);
    kept_block = std::malloc(88);
    return 0;
}

}  // namespace

extern "C" __declspec(dllexport) void plugin_keep_block() {}

// Never freed: a leak from before the exit.
extern "C" __declspec(dllexport) void plugin_leak_block() { kept_block = std::malloc(40); }

BOOL WINAPI DllMain(HINSTANCE, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_DETACH) {
        return TRUE;
    }
    // Each hook must leave the thread's state as it was, or the next block goes unseen.
    kept_block = std::malloc(56);
    kept_block = HeapAlloc(GetProcessHeap(), 0, 64);
    kept_block = std::malloc(72);
    // The handler runs inside the malloc hook, so its block is not tracked.
    const volatile std::size_t huge_size = SIZE_MAX / 2;
    _set_new_mode(1);
    _set_new_handler(&allocate_in_new_handler);
    kept_block = std::malloc(huge_size);
    _set_new_mode(0);
    void* const freed_twice = std::malloc(96);
    kept_block = freed_twice;
    std::free(freed_twice);
    std::free(kept_block);
    return TRUE;
}
