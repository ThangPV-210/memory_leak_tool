#include <windows.h>

#include <malloc.h>
#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

using ResizeFn = void* (*)(void* block, std::size_t size);

constexpr std::size_t small_size = 1000;
constexpr std::size_t large_size = 6000;
constexpr int warm_up_rounds = 1000;

ResizeFn resize = nullptr;
HANDLE resizing_started = nullptr;
HANDLE handler_entered = nullptr;

void* resize_plain(void* block, std::size_t size) { return std::realloc(block, size); }

void* resize_aligned(void* block, std::size_t size) { return _aligned_realloc(block, size, 64); }

void* resize_heap_block(void* block, std::size_t size) {
    const HANDLE heap = GetProcessHeap();
    return block == nullptr ? HeapAlloc(heap, 0, size) : HeapReAlloc(heap, 0, block, size);
}

ResizeFn find_resize(const char* name) {
    if (std::strcmp(name, "_aligned_realloc") == 0) {
        return &resize_aligned;
    }
    return std::strcmp(name, "HeapReAlloc") == 0 ? &resize_heap_block : &resize_plain;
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
