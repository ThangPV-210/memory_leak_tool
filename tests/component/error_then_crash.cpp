#include <windows.h>

#include "scenario.h"

int main() {
    // No crash dialog on the test machine.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    int* const number = new int(1);
    mlt::test::keep(number);
    delete number;
    delete static_cast<int*>(mlt::test::kept_block);
    int* volatile missing = nullptr;
    *missing = 1;
    return mlt::test::finish();
}
