#include <windows.h>

#include <cstdlib>
#include <cstring>

#include "scenario.h"

namespace {

constexpr DWORD list_error = 0xC0000004;
constexpr std::size_t jump_size = 12;

unsigned char* refresh_modules = nullptr;
unsigned char original_code[jump_size];
int failures_left = 0;
int failed_calls = 0;

void write_code(const unsigned char* code) {
    DWORD protection = 0;
    VirtualProtect(refresh_modules, jump_size, PAGE_EXECUTE_READWRITE, &protection);
    std::memcpy(refresh_modules, code, jump_size);
    VirtualProtect(refresh_modules, jump_size, protection, &protection);
    FlushInstructionCache(GetCurrentProcess(), refresh_modules, jump_size);
}

// Stands in for a DLL load at the wrong moment, which is too rare to test directly.
BOOL WINAPI failing_refresh(HANDLE process) {
    if (failures_left == 0) {
        write_code(original_code);
        return reinterpret_cast<BOOL(WINAPI*)(HANDLE)>(refresh_modules)(process);
    }
    --failures_left;
    ++failed_calls;
    SetLastError(list_error);
    return FALSE;
}

void replace_refresh() {
    // mlt loads the same copy.
    const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    refresh_modules =
        reinterpret_cast<unsigned char*>(GetProcAddress(dbghelp, "SymRefreshModuleList"));
    std::memcpy(original_code, refresh_modules, jump_size);
    // mov rax, failing_refresh; jmp rax
    unsigned char jump[jump_size] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
    BOOL(WINAPI* const target)(HANDLE) = &failing_refresh;
    std::memcpy(jump + 2, &target, sizeof(target));
    write_code(jump);
}

}  // namespace

// The first report meets this many failures; the exit report meets none.
int main(int argc, char** argv) {
    const int expected_failures = argc > 1 ? std::atoi(argv[1]) : 0;
    mlt::test::keep(std::malloc(24));
    replace_refresh();
    failures_left = expected_failures;
    mlt_report();
    mlt::test::check(failed_calls == expected_failures,
                     "mlt_report calls SymRefreshModuleList until its last try");
    return mlt::test::finish();
}
