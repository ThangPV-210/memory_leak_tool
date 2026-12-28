#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <iterator>

#include "scenario.h"

namespace {

constexpr int report_count = 10;

std::atomic<bool> stopping{false};

// Both plugins want one address, so they keep replacing each other there.
DWORD WINAPI load_and_unload(void* dll_name) {
    while (!stopping) {
        const HMODULE plugin = LoadLibraryW(static_cast<const wchar_t*>(dll_name));
        const auto allocate = reinterpret_cast<void* (*)()>(GetProcAddress(plugin, "plugin_leak"));
        if (allocate == nullptr) {
            mlt::test::check(false, "plugin loads");
            return 1;
        }
        std::free(allocate());
        FreeLibrary(plugin);
    }
    return 0;
}

}  // namespace

int main() {
    mlt::test::keep(std::malloc(32));
    static wchar_t first_name[] = L"first_version_plugin.dll";
    static wchar_t second_name[] = L"second_version_plugin.dll";
    HANDLE threads[4];
    for (std::size_t index = 0; index < std::size(threads); ++index) {
        threads[index] = CreateThread(nullptr, 0, &load_and_unload,
                                      index % 2 == 0 ? first_name : second_name, 0, nullptr);
    }
    for (int index = 0; index < report_count; ++index) {
        mlt_report();
    }
    stopping = true;
    WaitForMultipleObjects(static_cast<DWORD>(std::size(threads)), threads, TRUE, INFINITE);
    return mlt::test::finish();
}
