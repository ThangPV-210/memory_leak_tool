#pragma once

#include <windows.h>

#include <cstdlib>

#include "new/new_layer.h"

namespace mlt::test {

// Allocates as new and frees as delete[], through the exports of an mlt.dll loaded at runtime.
inline bool free_new_as_array(HMODULE mlt_module) {
    static constexpr CrtHeap heap{new_layer_version,
                                  [](std::size_t size, std::size_t) { return std::malloc(size); },
                                  [](void* ptr) { std::free(ptr); },
                                  nullptr,
                                  nullptr,
                                  nullptr};
    const auto allocate = reinterpret_cast<decltype(&mlt_new_allocate)>(
        GetProcAddress(mlt_module, "mlt_new_allocate"));
    const auto release =
        reinterpret_cast<decltype(&mlt_new_release)>(GetProcAddress(mlt_module, "mlt_new_release"));
    if (allocate == nullptr || release == nullptr) {
        return false;
    }
    release(NewKind::array, allocate(NewKind::scalar, 24, 0, &heap, nullptr), &heap, nullptr);
    return true;
}

}  // namespace mlt::test
