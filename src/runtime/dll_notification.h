#pragma once

#include <windows.h>

#include <winternl.h>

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

// The callback runs under the loader lock, before the code of a loaded DLL.
inline bool register_dll_notification(DllNotificationFn callback) {
    using RegisterFn =
        LONG(NTAPI*)(ULONG flags, DllNotificationFn callback, void* context, void** cookie);
    const auto register_notification = reinterpret_cast<RegisterFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    void* cookie = nullptr;
    return register_notification != nullptr &&
           register_notification(0, callback, nullptr, &cookie) >= 0;
}

}  // namespace mlt::runtime
