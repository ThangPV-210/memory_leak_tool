#pragma once

#include <windows.h>

#include <psapi.h>

#include <iterator>
#include <string_view>

#include "runtime/iat_patch.h"

namespace mlt::test {

inline BOOL WINAPI refuse_protection(void* address, SIZE_T size, DWORD protection,
                                     DWORD* old_protection) {
    wchar_t path[MAX_PATH];
    const DWORD length = K32GetMappedFileNameW(GetCurrentProcess(), address, path,
                                               static_cast<DWORD>(std::size(path)));
    if (std::wstring_view(path, length).find(L"\\late_plugin.dll") != std::wstring_view::npos) {
        return FALSE;
    }
    return VirtualProtect(address, size, protection, old_protection);
}

// From here on mlt cannot make the import table of late_plugin.dll writable, as with a DLL some
// policy protects.
inline bool refuse_patching() {
    auto* const mlt_base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"mlt.dll"));
    void* const real = reinterpret_cast<void*>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "VirtualProtect"));
    bool replaced = false;
    mlt::runtime::for_each_import_slot(mlt_base, [&](void** slot) {
        DWORD old_protect = 0;
        if (*slot == real && VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old_protect)) {
            *slot = reinterpret_cast<void*>(&refuse_protection);
            VirtualProtect(slot, sizeof(void*), old_protect, &old_protect);
            replaced = true;
        }
        return true;
    });
    return replaced;
}

}  // namespace mlt::test
