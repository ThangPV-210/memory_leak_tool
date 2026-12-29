#include <windows.h>

#include <malloc.h>
#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"
#ifdef WITH_WINDOWS_PLUGIN
#include "windows_plugin.h"
#endif

namespace {

using ResizeFn = void* (*)(void* block, std::size_t size);

constexpr std::size_t small_size = 1000;
constexpr std::size_t large_size = 6000;
constexpr int warm_up_rounds = 1000;

ResizeFn resize = nullptr;
HANDLE resizing_started = nullptr;
HANDLE handler_entered = nullptr;

// mlt does not track what the Windows DLL allocates, so the exe always makes the first block.
#ifdef WITH_WINDOWS_PLUGIN
void* resize_plain(void* block, std::size_t size) {
    return block == nullptr ? std::malloc(size) : windows_realloc(block, size);
}

void* resize_counted(void* block, std::size_t size) {
    return block == nullptr ? std::malloc(size) : windows_recalloc(block, 1, size);
}

void* resize_aligned(void* block, std::size_t size) {
    return block == nullptr ? _aligned_malloc(size, 64) : windows_aligned_realloc(block, size, 64);
}

void* resize_heap_block(void* block, std::size_t size) {
    const HANDLE heap = GetProcessHeap();
    return block == nullptr ? HeapAlloc(heap, 0, size) : windows_heap_realloc(heap, 0, block, size);
}
#else
void* resize_plain(void* block, std::size_t size) { return std::realloc(block, size); }

void* resize_counted(void* block, std::size_t size) { return _recalloc(block, 1, size); }

void* resize_aligned(void* block, std::size_t size) { return _aligned_realloc(block, size, 64); }

void* resize_heap_block(void* block, std::size_t size) {
    const HANDLE heap = GetProcessHeap();
    return block == nullptr ? HeapAlloc(heap, 0, size) : HeapReAlloc(heap, 0, block, size);
}
#endif

// Shrinks and grows inside the memory of the first block, which never moves.
void* resize_in_place(void* block, std::size_t size) {
    if (block == nullptr) {
        return std::malloc(large_size);
    }
    const std::size_t new_size = size / 20;
#ifdef WITH_WINDOWS_PLUGIN
    windows_expand(block, new_size);
#else
    mlt::test::keep(_expand(block, new_size));
#endif
    return block;
}

struct NamedResize {
    const char* name;
    ResizeFn resize;
};

constexpr NamedResize named_resizes[] = {{"realloc", &resize_plain},
                                         {"_recalloc", &resize_counted},
                                         {"_aligned_realloc", &resize_aligned},
                                         {"HeapReAlloc", &resize_heap_block},
                                         {"_expand", &resize_in_place}};

ResizeFn find_resize(const char* name) {
    for (const NamedResize& entry : named_resizes) {
        if (std::strcmp(name, entry.name) == 0) {
            return entry.resize;
        }
    }
    mlt::test::check(false, "the function is known");
    return &resize_plain;
}

DWORD WINAPI resize_forever(void*) {
    void* block = nullptr;
    for (int round = 0;; ++round) {
        block = resize(block, round % 2 == 0 ? small_size : large_size);
        mlt::test::keep(block);
        if (round == warm_up_rounds) {
            SetEvent(resizing_started);
        }
    }
}

// With new mode 1 the CRT runs this inside its malloc, so the thread never leaves the hook.
int block_forever(std::size_t) {
    SetEvent(handler_entered);
    Sleep(INFINITE);
    return 0;
}

DWORD WINAPI enter_new_handler(void*) {
    mlt::test::keep(std::malloc(SIZE_MAX / 2));
    return 0;
}

void start_stuck_thread() {
    handler_entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    _set_new_mode(1);
    _set_new_handler(&block_forever);
    CreateThread(nullptr, 0, &enter_new_handler, nullptr, 0, nullptr);
    WaitForSingleObject(handler_entered, INFINITE);
}

}  // namespace

// Usage: FUNCTION [stuck]. One leaked block is resized until the process ends, and the exit report
// must list it. With "stuck" another thread never leaves malloc.
int main(int argc, char** argv) {
    // The debug CRT would open a dialog box and wait.
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    _CrtSetReportMode(_CRT_ERROR, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ERROR, _CRTDBG_FILE_STDERR);
    resize = find_resize(argc > 1 ? argv[1] : "");
    resizing_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (argc > 2) {
        start_stuck_thread();
    }
    CreateThread(nullptr, 0, &resize_forever, nullptr, 0, nullptr);
    WaitForSingleObject(resizing_started, INFINITE);
    return mlt::test::finish();
}
