// Replaces operator new and delete of the module it is compiled into.
#include "new_layer.h"

#include <crtdbg.h>
#include <intrin.h>
#include <malloc.h>
#include <new.h>

#include <cstdint>
#include <cstdlib>
#include <new>

// Inlined by /LTCG, _ReturnAddress would name the wrong caller.
#define MLT_NOINLINE __declspec(noinline)

namespace {

using mlt::NewKind;

void* allocate_from_crt(std::size_t size, std::size_t alignment) {
    return alignment == 0 ? std::malloc(size) : _aligned_malloc(size, alignment);
}

void free_to_crt(void* ptr) { std::free(ptr); }

void aligned_free_to_crt(void* ptr) { _aligned_free(ptr); }

std::size_t size_in_crt(void* ptr) { return _msize(ptr); }

#ifdef _DEBUG
int is_valid_crt_pointer(const void* ptr) { return _CrtIsValidHeapPointer(ptr); }
#else
constexpr int (*is_valid_crt_pointer)(const void*) = nullptr;
#endif

constexpr mlt::CrtHeap crt_heap{mlt::new_layer_version, &allocate_from_crt, &free_to_crt,
                                &aligned_free_to_crt,   &size_in_crt,       is_valid_crt_pointer};

void* allocate(NewKind kind, std::size_t size, std::size_t alignment, const void* caller) {
    for (;;) {
        void* const block = mlt_new_allocate(kind, size, alignment, &crt_heap, caller);
        if (block != nullptr) {
            return block;
        }
        // Same failure path as the CRT's own operator new.
        if (_callnewh(size) == 0) {
            if (size == SIZE_MAX) {
                throw std::bad_array_new_length();
            }
            throw std::bad_alloc();
        }
    }
}

void* allocate_nothrow(NewKind kind, std::size_t size, std::size_t alignment,
                       const void* caller) noexcept {
    try {
        return allocate(kind, size, alignment, caller);
    } catch (...) {
        return nullptr;
    }
}

void release(NewKind kind, void* ptr, const void* caller) noexcept {
    if (ptr != nullptr) {
        mlt_new_release(kind, ptr, &crt_heap, caller);
    }
}

}  // namespace

MLT_NOINLINE void* operator new(std::size_t size) {
    return allocate(NewKind::scalar, size, 0, _ReturnAddress());
}

MLT_NOINLINE void* operator new[](std::size_t size) {
    return allocate(NewKind::array, size, 0, _ReturnAddress());
}

MLT_NOINLINE void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    return allocate_nothrow(NewKind::scalar, size, 0, _ReturnAddress());
}

MLT_NOINLINE void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    return allocate_nothrow(NewKind::array, size, 0, _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr) noexcept {
    release(NewKind::scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr) noexcept {
    release(NewKind::array, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr, std::size_t) noexcept {
    release(NewKind::scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr, std::size_t) noexcept {
    release(NewKind::array, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr, const std::nothrow_t&) noexcept {
    release(NewKind::scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr, const std::nothrow_t&) noexcept {
    release(NewKind::array, ptr, _ReturnAddress());
}

#ifdef __cpp_aligned_new
MLT_NOINLINE void* operator new(std::size_t size, std::align_val_t alignment) {
    return allocate(NewKind::aligned_scalar, size, static_cast<std::size_t>(alignment),
                    _ReturnAddress());
}

MLT_NOINLINE void* operator new[](std::size_t size, std::align_val_t alignment) {
    return allocate(NewKind::aligned_array, size, static_cast<std::size_t>(alignment),
                    _ReturnAddress());
}

MLT_NOINLINE void* operator new(std::size_t size, std::align_val_t alignment,
                                const std::nothrow_t&) noexcept {
    return allocate_nothrow(NewKind::aligned_scalar, size, static_cast<std::size_t>(alignment),
                            _ReturnAddress());
}

MLT_NOINLINE void* operator new[](std::size_t size, std::align_val_t alignment,
                                  const std::nothrow_t&) noexcept {
    return allocate_nothrow(NewKind::aligned_array, size, static_cast<std::size_t>(alignment),
                            _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr, std::align_val_t) noexcept {
    release(NewKind::aligned_scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr, std::align_val_t) noexcept {
    release(NewKind::aligned_array, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr, std::size_t, std::align_val_t) noexcept {
    release(NewKind::aligned_scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr, std::size_t, std::align_val_t) noexcept {
    release(NewKind::aligned_array, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete(void* ptr, std::align_val_t, const std::nothrow_t&) noexcept {
    release(NewKind::aligned_scalar, ptr, _ReturnAddress());
}

MLT_NOINLINE void operator delete[](void* ptr, std::align_val_t, const std::nothrow_t&) noexcept {
    release(NewKind::aligned_array, ptr, _ReturnAddress());
}
#endif
