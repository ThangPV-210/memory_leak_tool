#include <windows.h>

#include "scenario.h"

// Links HeapAlloc and HeapFree with /DELAYLOAD, so their slots are filled in by the first call.
int main() {
    HeapFree(GetProcessHeap(), 0, HeapAlloc(GetProcessHeap(), 0, 24));
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 81));
    mlt_report();
    return mlt::test::finish();
}
