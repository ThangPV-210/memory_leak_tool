#include <cstdlib>
#include "scenario.h"

// _Exit skips atexit, so only the DLL_PROCESS_DETACH fallback can report. Any argument: no leak.
int main(int argument_count, char**) {
    if (argument_count == 1) {
        mlt::test::keep(std::malloc(24));
    }
    std::_Exit(mlt::test::finish());
}
