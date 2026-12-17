#include <cstdlib>
#include "scenario.h"

// _Exit skips atexit, so only the DLL_PROCESS_DETACH fallback can report.
int main() {
    mlt::test::keep(std::malloc(24));
    std::_Exit(mlt::test::finish());
}
