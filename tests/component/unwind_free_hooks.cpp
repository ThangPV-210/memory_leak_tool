#include <windows.h>

#include "runtime/iat_patch.h"
#include "scenario.h"

// MSVC calls _local_unwind for a return inside __try with __finally. That takes a lock of ntdll,
// and a thread suspended with it in a hook would hang the exit.
int main() {
    const auto* const image = reinterpret_cast<const unsigned char*>(GetModuleHandleW(L"mlt.dll"));
    bool has_imports = false;
    bool unwinds = false;
    mlt::runtime::for_each_named_import(image, [&](const mlt::runtime::NamedImport& import) {
        has_imports = true;
        unwinds = unwinds || import.name == "_local_unwind";
        return true;
    });
    mlt::test::check(has_imports, "mlt.dll has imports");
    mlt::test::check(!unwinds, "no hook leaves a __try block by unwinding");
    return mlt::test::finish();
}
