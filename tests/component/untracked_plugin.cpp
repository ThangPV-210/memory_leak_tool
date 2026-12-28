#include <windows.h>

#include <cstddef>
#include <cstdlib>
#include <new>

#define UNTRACKED_PLUGIN_API extern "C" __declspec(dllexport)

// Loaded late, and mlt tracks none of its allocations.
UNTRACKED_PLUGIN_API void* plugin_malloc() { return std::malloc(40); }
UNTRACKED_PLUGIN_API void plugin_free(void* block) { std::free(block); }
UNTRACKED_PLUGIN_API void* plugin_new() { return ::operator new(40); }
UNTRACKED_PLUGIN_API void* plugin_new_array() { return ::operator new[](40); }
UNTRACKED_PLUGIN_API void* plugin_aligned_malloc() { return _aligned_malloc(40, 64); }
UNTRACKED_PLUGIN_API void plugin_aligned_free(void* block) { _aligned_free(block); }
UNTRACKED_PLUGIN_API void* plugin_heap_alloc() { return HeapAlloc(GetProcessHeap(), 0, 40); }
UNTRACKED_PLUGIN_API void plugin_heap_free(void* block) { HeapFree(GetProcessHeap(), 0, block); }
