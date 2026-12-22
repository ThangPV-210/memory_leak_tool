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

// The CRT that owns the block; mlt.dll itself may link another one.
struct CrtHeap {
    void (*free)(void* ptr);
    void (*aligned_free)(void* ptr);
    // Debug CRT only, whose blocks start after a header; null for the release CRT.
    int (*is_valid_pointer)(const void* ptr);
};

using NewAllocateFn = void* (*)(std::size_t size, std::size_t alignment);

}  // namespace mlt

extern "C" {
// Returns null when the allocation fails; the caller runs the new handler outside mlt.
MLT_NEW_LAYER_API void* mlt_new_allocate(mlt::NewKind kind, std::size_t size, std::size_t alignment,
                                         mlt::NewAllocateFn allocate, const void* caller);
MLT_NEW_LAYER_API void mlt_new_release(mlt::NewKind kind, void* ptr, const mlt::CrtHeap* heap,
                                       const void* caller);
}
