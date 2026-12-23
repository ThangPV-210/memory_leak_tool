#include <windows.h>

#include <cstdlib>

extern "C" BOOL WINAPI plugin_entry(HINSTANCE, DWORD, LPVOID) { return TRUE; }

// Uses the shared CRT without its startup, and all code page calls a static CRT would import.
extern "C" __declspec(dllexport) void* allocate_for_code_page() {
    CPINFO info{};
    const UINT code_page = IsValidCodePage(GetACP()) ? GetACP() : GetOEMCP();
    return GetCPInfo(code_page, &info) ? std::malloc(info.MaxCharSize) : nullptr;
}
