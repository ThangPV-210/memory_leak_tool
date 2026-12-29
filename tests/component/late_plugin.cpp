#include <malloc.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

#define LATE_PLUGIN_API extern "C" __declspec(dllexport)

namespace {

constexpr std::size_t cookie_size = 32;
constexpr std::size_t array_alignment = 64;

std::size_t array_offset = 0;

}  // namespace

// Loaded after mlt.dll; mlt sees these calls unless the scenario keeps it from patching.
LATE_PLUGIN_API void* late_malloc() { return std::malloc(24); }
LATE_PLUGIN_API void* late_new() { return ::operator new(24); }
LATE_PLUGIN_API void* late_new_array() { return ::operator new[](24); }
LATE_PLUGIN_API void* late_aligned_new_array() {
    return _aligned_offset_malloc(64, array_alignment, array_offset);
}
LATE_PLUGIN_API void late_free(void* block) { std::free(block); }
LATE_PLUGIN_API void late_aligned_delete(void* block) {
    // The next array then starts right after the cookie of this block if it reuses the memory.
    array_offset = (0 - reinterpret_cast<std::uintptr_t>(block) - cookie_size) % array_alignment;
    ::operator delete(block, std::align_val_t{32});
}
LATE_PLUGIN_API void late_leak() {
    static void* volatile kept_block = nullptr;
    kept_block = std::malloc(56);
}
