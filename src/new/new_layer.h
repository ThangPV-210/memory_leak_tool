#pragma once

#include <cstddef>

// Internal contract between mlt.dll and mlt_new.cpp, which is compiled into the user's module.
#ifdef MLT_BUILDING_DLL
#define MLT_NEW_LAYER_API __declspec(dllexport)
#else
#define MLT_NEW_LAYER_API __declspec(dllimport)
#endif

namespace mlt {

enum class NewKind : int { scalar, array, aligned_scalar, aligned_array };

// Raise on any change below; NewKind and the members up to aligned_free must never change.
constexpr int new_layer_version = 1;

// The CRT that owns the block; mlt.dll itself may link another one.
struct CrtHeap {
    int version;
    void* (*allocate)(std::size_t size, std::size_t alignment);
    void (*free)(void* ptr);
    void (*aligned_free)(void* ptr);
    // Only called for a live plain block.
    std::size_t (*size_of)(void* ptr);
    // Debug CRT only, whose blocks start after a header; null for the release CRT.
    int (*is_valid_pointer)(const void* ptr);
};

}  // namespace mlt

extern "C" {
// Returns null on failure; in new mode 1 the CRT's new handler may throw through this call.
MLT_NEW_LAYER_API void* mlt_new_allocate(mlt::NewKind kind, std::size_t size, std::size_t alignment,
                                         const mlt::CrtHeap* heap,
                                         const void* caller) noexcept(false);
MLT_NEW_LAYER_API void mlt_new_release(mlt::NewKind kind, void* ptr, const mlt::CrtHeap* heap,
                                       const void* caller);
}
