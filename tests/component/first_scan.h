#pragma once

#include <windows.h>

#include <string>

namespace mlt::test {

// Set by watch_host once the first scan of this program has come. Whoever asks first creates it.
inline HANDLE open_first_scan_event(DWORD process_id) {
    const std::wstring name = L"mlt_test_first_scan_" + std::to_wstring(process_id);
    return CreateEventW(nullptr, TRUE, FALSE, name.c_str());
}

// On a busy PC the thread of mlt.dll may not run for a while.
inline bool wait_for_first_scan() {
    constexpr DWORD longest_wait_ms = 30'000;
    const HANDLE first_scan = open_first_scan_event(GetCurrentProcessId());
    return WaitForSingleObject(first_scan, longest_wait_ms) == WAIT_OBJECT_0;
}

}  // namespace mlt::test
