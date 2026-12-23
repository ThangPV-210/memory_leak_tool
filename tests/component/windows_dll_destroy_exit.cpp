#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "scenario.h"
#include "windows_plugin.h"

extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

using RtlDestroyHeapFn = void*(NTAPI*)(void*);

// Big enough for their own pages, which the CRT heap can get once the heap is gone.
constexpr std::size_t block_size = 600'000;
constexpr int block_count = 100;
constexpr int max_round_count = 100;

RtlDestroyHeapFn real_destroy = nullptr;
HANDLE destroy_started = nullptr;
HANDLE gate_closed = nullptr;
HANDLE destroy_finished = nullptr;
void* heap_blocks[block_count] = {};
char text[block_size] = {};

void* NTAPI destroy_past_gate(void* heap) {
    SetEvent(destroy_started);
    WaitForSingleObject(gate_closed, INFINITE);
    return real_destroy(heap);
}

DWORD WINAPI destroy_heap(void* heap) {
    windows_heap_destroy(heap);
    SetEvent(destroy_finished);
    return 0;
}

#ifndef _DEBUG
bool is_old_address(const void* block) {
    return std::find(std::begin(heap_blocks), std::end(heap_blocks), block) !=
           std::end(heap_blocks);
}

// The heap picks the page of a large block at random, so one try may miss.
bool free_copy_at_old_address() {
    bool found = false;
    for (int round = 0; round < max_round_count && !found; ++round) {
        char* copies[block_count] = {};
        for (char*& copy : copies) {
            copy = _strdup(text);
            found = found || is_old_address(copy);
        }
        for (char* const copy : copies) {
            std::free(copy);
        }
    }
    return found;
}
#endif

// Destroyed after the exit gate closed, with the thread still inside HeapDestroy.
struct LateUser {
    ~LateUser() {
        SetEvent(gate_closed);
        WaitForSingleObject(destroy_finished, INFINITE);
#ifndef _DEBUG
        // The debug CRT puts a header before each block, so no address matches there.
        mlt::test::check(free_copy_at_old_address(), "_strdup reuses the address of a block");
#endif
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUser late_user;

}  // namespace

int main() {
    plugin_leak_block();
    real_destroy = reinterpret_cast<RtlDestroyHeapFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDestroyHeap"));
    windows_replace_rtl_destroy_heap(reinterpret_cast<void*>(&destroy_past_gate));
    destroy_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    gate_closed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    destroy_finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE heap = HeapCreate(0, 0, 0);
    for (void*& block : heap_blocks) {
        block = HeapAlloc(heap, 0, block_size);
    }
    std::memset(text, 'a', block_size - 1);
    CreateThread(nullptr, 0, &destroy_heap, heap, 0, nullptr);
    WaitForSingleObject(destroy_started, INFINITE);
    return mlt::test::finish();
}
