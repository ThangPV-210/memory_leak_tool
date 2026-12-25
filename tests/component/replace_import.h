#pragma once

#include <windows.h>

#include <cstddef>

namespace mlt::test {

// From now on, mlt.dll calls the replacement of this kernel32 function. False when it has no import
// of it.
template <class Function>
bool replace_mlt_import(const char* name, Function* replacement) {
    auto* const base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"mlt.dll"));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const IMAGE_DATA_DIRECTORY& imports =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IAT];
    auto* const slots = reinterpret_cast<void**>(base + imports.VirtualAddress);
    const void* const original =
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), name));
    for (std::size_t index = 0; index < imports.Size / sizeof(void*); ++index) {
        if (slots[index] != original) {
            continue;
        }
        DWORD protection = 0;
        VirtualProtect(&slots[index], sizeof(void*), PAGE_READWRITE, &protection);
        slots[index] = reinterpret_cast<void*>(replacement);
        VirtualProtect(&slots[index], sizeof(void*), protection, &protection);
        return true;
    }
    return false;
}

}  // namespace mlt::test
