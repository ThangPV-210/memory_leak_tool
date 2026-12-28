#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <new>

#include "scenario.h"

namespace {

using AllocateFn = void* (*)();
using ReleaseFn = void (*)(void*);

// Often enough for the heap to hand out freed addresses again.
constexpr int round_count = 500;
constexpr int load_count = 3;

HMODULE plugin = nullptr;

template <class Function>
Function find_export(const char* name) {
    const auto function = reinterpret_cast<Function>(GetProcAddress(plugin, name));
    if (function == nullptr) {
        mlt::test::check(false, name);
        ExitProcess(1);
    }
    return function;
}

// Blocks go both ways through the shared CRT, and each release matches its allocation.
void pass_crt_blocks() {
    const auto free_there = find_export<ReleaseFn>("plugin_free");
    const auto aligned_free_there = find_export<ReleaseFn>("plugin_aligned_free");
    const auto malloc_there = find_export<AllocateFn>("plugin_malloc");
    const auto new_there = find_export<AllocateFn>("plugin_new");
    const auto new_array_there = find_export<AllocateFn>("plugin_new_array");
    const auto aligned_malloc_there = find_export<AllocateFn>("plugin_aligned_malloc");
    for (int round = 0; round < round_count; ++round) {
        free_there(std::malloc(40));
        ::operator delete(new_there());
        free_there(std::malloc(40));
        ::operator delete[](new_array_there());
        aligned_free_there(_aligned_malloc(40, 64));
        std::free(malloc_there());
        std::free(std::realloc(malloc_there(), 400));
        _aligned_free(aligned_malloc_there());
        _aligned_free(_aligned_realloc(aligned_malloc_there(), 400, 64));
    }
}

void pass_heap_blocks() {
    const auto free_there = find_export<ReleaseFn>("plugin_heap_free");
    const auto allocate_there = find_export<AllocateFn>("plugin_heap_alloc");
    const HANDLE heap = GetProcessHeap();
    for (int round = 0; round < round_count; ++round) {
        free_there(HeapAlloc(heap, 0, 40));
        HeapFree(heap, 0, allocate_there());
        HeapFree(heap, 0, HeapReAlloc(heap, 0, allocate_there(), 400));
    }
}

}  // namespace

// Usage: PLUGIN shared or PLUGIN static, which names the CRT of the plugin.
int main(int argument_count, char** arguments) {
    if (argument_count != 3) {
        return 1;
    }
    mlt_version();
    for (int load = 0; load < load_count; ++load) {
        plugin = LoadLibraryA(arguments[1]);
        if (std::strcmp(arguments[2], "shared") == 0) {
            pass_crt_blocks();
        }
        pass_heap_blocks();
        FreeLibrary(plugin);
    }
    plugin = LoadLibraryA(arguments[1]);
    // Not listed, as mlt does not see it.
    find_export<AllocateFn>("plugin_heap_alloc")();
    mlt::test::keep(std::malloc(24));
    mlt_report();
    return mlt::test::finish();
}
