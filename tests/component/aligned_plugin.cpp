#include <malloc.h>

#include <cstddef>

namespace {

// Allocated when the DLL loads.
void* const early_block = _aligned_malloc(300, 64);
void* const early_offset_block = _aligned_offset_malloc(300, 64, 20);

}  // namespace

extern "C" __declspec(dllexport) void* plugin_early_block() { return early_block; }
extern "C" __declspec(dllexport) void* plugin_early_offset_block() { return early_offset_block; }
extern "C" __declspec(dllexport) void* plugin_aligned_malloc(std::size_t size) {
    return _aligned_malloc(size, 64);
}
extern "C" __declspec(dllexport) void* plugin_aligned_offset_malloc(std::size_t size) {
    return _aligned_offset_malloc(size, 64, 20);
}
