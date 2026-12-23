#pragma once

#include <windows.h>

#include "runtime/iat_patch.h"

namespace mlt::test {

inline BOOL WINAPI refuse_protection(void*, SIZE_T, DWORD, DWORD*) { return FALSE; }

// From here on mlt cannot make an import table writable, as with a DLL some policy protects.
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
