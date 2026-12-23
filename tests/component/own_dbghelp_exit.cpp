#include <windows.h>

#include <cstdlib>
#include <initializer_list>

#include "scenario.h"

int main() {
    mlt_version();
    for (const wchar_t* name : {L"dbghelp.dll", L"dbgcore.dll"}) {
        mlt::test::check(GetModuleHandleW(name) == nullptr, "mlt keeps no DbgHelp file loaded");
        const HMODULE module = LoadLibraryW(name);
        mlt::test::check(module != nullptr && GetProcAddress(module, "is_own_copy") != nullptr,
                         "the program gets its own copy");
    }
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
