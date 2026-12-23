#include <crtdbg.h>

#include <clocale>
#include <cstdlib>
#include <cstring>

#include "scenario.h"

// Built with /MTd.
int main(int, char** argv) {
    if (std::strcmp(argv[1], "delayed_free") == 0) {
        _CrtSetDbgFlag(_CRTDBG_ALLOC_MEM_DF | _CRTDBG_DELAY_FREE_MEM_DF);
        void* volatile block = std::malloc(200);
        std::free(block);
        return mlt::test::finish();
    }
    // The debug heap marks the program's blocks as ignored now, but still marks its own as such.
    _CrtSetDbgFlag(0);
    std::setlocale(LC_ALL, "en-US");
    mlt::test::keep(std::malloc(100));
    return mlt::test::finish();
}
