#include <windows.h>

#include <cstddef>
#include <cstdlib>
#include <new>

#define UNTRACKED_PLUGIN_API extern "C" __declspec(dllexport)

namespace {

#ifdef _DEBUG
constexpr const wchar_t* crt_name = L"ucrtbased.dll";
#else
constexpr const wchar_t* crt_name = L"ucrtbase.dll";
#endif

template <class Function>
Function look_up(const wchar_t* module_name, const char* name) {
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(module_name), name));
}

}  // namespace

// Loaded late. mlt tracks its allocations only while the module list has room.
UNTRACKED_PLUGIN_API void* plugin_malloc() { return std::malloc(40); }
UNTRACKED_PLUGIN_API void plugin_free(void* block) { std::free(block); }
UNTRACKED_PLUGIN_API void* plugin_new() { return ::operator new(40); }
UNTRACKED_PLUGIN_API void* plugin_new_array() { return ::operator new[](40); }
UNTRACKED_PLUGIN_API void* plugin_aligned_malloc() { return _aligned_malloc(40, 64); }
UNTRACKED_PLUGIN_API void plugin_aligned_free(void* block) { _aligned_free(block); }
UNTRACKED_PLUGIN_API void* plugin_heap_alloc() { return HeapAlloc(GetProcessHeap(), 0, 40); }
UNTRACKED_PLUGIN_API void plugin_heap_free(void* block) { HeapFree(GetProcessHeap(), 0, block); }
UNTRACKED_PLUGIN_API void* plugin_looked_up_heap_alloc() {
    return look_up<decltype(&HeapAlloc)>(L"kernel32.dll", "HeapAlloc")(GetProcessHeap(), 0, 40);
}
UNTRACKED_PLUGIN_API void plugin_looked_up_heap_free(void* block) {
    look_up<decltype(&HeapFree)>(L"kernel32.dll", "HeapFree")(GetProcessHeap(), 0, block);
}
UNTRACKED_PLUGIN_API void plugin_looked_up_free(void* block) {
    look_up<void(__cdecl*)(void*)>(crt_name, "free")(block);
}
