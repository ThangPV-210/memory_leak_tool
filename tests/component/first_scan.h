#pragma once

#include <windows.h>

#include <string>

namespace mlt::test {

// Set by watch_host once the first scan of this program has come. Whoever asks first creates it.
inline HANDLE open_first_scan_event(DWORD process_id) {
    const std::wstring name = L"mlt_test_first_scan_" + std::to_wstring(process_id);
    return CreateEventW(nullptr, TRUE, FALSE, name.c_str());
}

}  // namespace mlt::test
