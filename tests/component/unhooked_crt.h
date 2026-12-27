#pragma once

#include <windows.h>

#include <malloc.h>

#include <cstddef>
#include <cstring>

namespace mlt::test {

// Looks the function up past the import table, so mlt does not see its calls.
template <class Function>
Function unhooked_crt([[maybe_unused]] Function imported, [[maybe_unused]] const char* name) {
#ifndef _DLL
    // A static CRT has no imports that mlt could hook.
    return imported;
#elif defined(_DEBUG)
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"ucrtbased.dll"), name));
#else
    return reinterpret_cast<Function>(GetProcAddress(GetModuleHandleW(L"ucrtbase.dll"), name));
#endif
}

inline char* unseen_strdup(const char* text) { return unhooked_crt(&_strdup, "_strdup")(text); }

inline void* unseen_recalloc(void* block, std::size_t count, std::size_t size) {
    return unhooked_crt(&_recalloc, "_recalloc")(block, count, size);
}

inline void* unseen_aligned_realloc(void* block, std::size_t size, std::size_t alignment) {
    return unhooked_crt(&_aligned_realloc, "_aligned_realloc")(block, size, alignment);
}

inline void* unseen_aligned_offset_malloc(std::size_t size, std::size_t alignment,
                                          std::size_t offset) {
    return unhooked_crt(&_aligned_offset_malloc, "_aligned_offset_malloc")(size, alignment, offset);
}

}  // namespace mlt::test
