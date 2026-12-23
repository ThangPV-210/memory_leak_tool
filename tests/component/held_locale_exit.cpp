#include <windows.h>

#include <cstdlib>

#include "scenario.h"

namespace {

HANDLE locale_held = nullptr;

// DbgHelp needs msvcp_win.dll, whose DllMain waits for the locale lock of ucrtbase.dll.
DWORD WINAPI hold_locale_lock(void*) {
    const FARPROC lock_locales = GetProcAddress(LoadLibraryW(L"ucrtbase.dll"), "_lock_locales");
    reinterpret_cast<void(__cdecl*)()>(lock_locales)();
    SetEvent(locale_held);
    Sleep(INFINITE);
    return 0;
}

}  // namespace

int main() {
    mlt_version();
    mlt::test::keep(std::malloc(24));
    locale_held = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CloseHandle(CreateThread(nullptr, 0, &hold_locale_lock, nullptr, 0, nullptr));
    WaitForSingleObject(locale_held, INFINITE);
    return mlt::test::finish();
}
