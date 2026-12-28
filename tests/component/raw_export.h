#pragma once

#include <windows.h>

#include <winternl.h>

#include <cstring>

namespace mlt::test {

// The export itself, though GetProcAddress returns mlt's hook.
template <class Function>
Function raw_export(const wchar_t* module_name, const char* name) {
    using GetProcedureFn = LONG(NTAPI*)(HMODULE, const ANSI_STRING*, ULONG, void**);
    const auto get_procedure = reinterpret_cast<GetProcedureFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrGetProcedureAddress"));
    const auto length = static_cast<USHORT>(std::strlen(name));
    const ANSI_STRING export_name{length, length, const_cast<char*>(name)};
    void* function = nullptr;
    get_procedure(GetModuleHandleW(module_name), &export_name, 0, &function);
    return reinterpret_cast<Function>(function);
}

}  // namespace mlt::test
