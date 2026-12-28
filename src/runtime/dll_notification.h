#pragma once

#include <windows.h>

#include <winternl.h>

// Only a test build of mlt.dll sets another one.
#ifndef MLT_DLL_NOTICE_FUNCTION
#define MLT_DLL_NOTICE_FUNCTION "LdrRegisterDllNotification"
#endif

namespace mlt::runtime {

constexpr ULONG dll_loaded = 1;
constexpr ULONG dll_unloaded = 2;

struct DllNotificationData {
    ULONG flags;
    const UNICODE_STRING* full_path;
    const UNICODE_STRING* base_name;
    void* base;
    ULONG image_size;
};

using DllNotificationFn = void(CALLBACK*)(ULONG reason, const DllNotificationData* data,
                                          void* context);

// The callback runs before the code of a loaded DLL, with its imports filled in. Only an unload
// holds the loader lock, but the loader runs one callback at a time.
// Seen on Windows 11 26200; the documentation promises neither, and the API may change.
inline bool register_dll_notification(DllNotificationFn callback) {
    using RegisterFn =
        LONG(NTAPI*)(ULONG flags, DllNotificationFn callback, void* context, void** cookie);
    const auto register_notification = reinterpret_cast<RegisterFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), MLT_DLL_NOTICE_FUNCTION));
    void* cookie = nullptr;
    return register_notification != nullptr &&
           register_notification(0, callback, nullptr, &cookie) >= 0;
}

}  // namespace mlt::runtime
