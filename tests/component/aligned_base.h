#pragma once

#include <windows.h>

#include <crtdbg.h>

#include <cstddef>
#include <cstdint>

namespace mlt::test {

// Where the UCRT keeps the plain block of an aligned one, counted in pointers below it.
#ifdef _DEBUG
constexpr int aligned_base_index = -2;
constexpr std::size_t aligned_header_size = 16;
#else
constexpr int aligned_base_index = -1;
constexpr std::size_t aligned_header_size = 8;
#endif

inline void* aligned_base(void* aligned_block) {
    const std::uintptr_t header =
        reinterpret_cast<std::uintptr_t>(aligned_block) & ~std::uintptr_t{7};
    return reinterpret_cast<void**>(header)[aligned_base_index];
}

inline bool is_live_base(void* base) {
#ifdef _DEBUG
    return _CrtIsValidHeapPointer(base) != 0;
#else
    return HeapValidate(GetProcessHeap(), 0, base) != FALSE;
#endif
}

}  // namespace mlt::test
