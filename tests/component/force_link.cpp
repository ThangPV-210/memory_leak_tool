#include <windows.h>

#include "scenario.h"

// Calls no mlt API: the header alone must keep mlt.dll loaded.
int main() {
    mlt::test::check(GetModuleHandleW(L"mlt.dll") != nullptr, "mlt.dll is loaded");
    return mlt::test::finish();
}
