#include <cstddef>
#include <cstdlib>
#include <new>

#define LATE_PLUGIN_API extern "C" __declspec(dllexport)

// Loaded after mlt.dll; mlt sees these calls unless the scenario keeps it from patching.
LATE_PLUGIN_API void* late_malloc() { return std::malloc(24); }
LATE_PLUGIN_API void* late_new() { return ::operator new(24); }
LATE_PLUGIN_API void* late_new_array() { return ::operator new[](24); }
LATE_PLUGIN_API void* late_aligned_new_array() {
    return ::operator new[](64, std::align_val_t{64});
}
LATE_PLUGIN_API void late_free(void* block) { std::free(block); }
LATE_PLUGIN_API void late_aligned_delete(void* block) {
    ::operator delete(block, std::align_val_t{32});
}
LATE_PLUGIN_API void late_leak() {
    static void* volatile kept_block = nullptr;
    kept_block = std::malloc(56);
}
