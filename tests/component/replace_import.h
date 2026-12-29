#pragma once

#include <windows.h>

#include <cstddef>
#include <cstring>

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

// Returns the function the import led to, or null when the module has no such import.
inline void* replace_import(HMODULE module, const char* name, void* replacement) {
    void* original = nullptr;
    auto* const base = reinterpret_cast<unsigned char*>(module);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS64*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD imports =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    for (auto* library = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + imports);
         library->Name != 0; ++library) {
        auto* names =
            reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + library->OriginalFirstThunk);
        auto* slot = reinterpret_cast<void**>(base + library->FirstThunk);
        for (; names->u1.AddressOfData != 0; ++names, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL64(names->u1.Ordinal)) {
                continue;
            }
            const auto* const import =
                reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (std::strcmp(import->Name, name) == 0) {
                original = *slot;
                DWORD old_protect = 0;
                VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect);
                *slot = replacement;
                VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
            }
        }
    }
    return original;
}

}  // namespace mlt::test
