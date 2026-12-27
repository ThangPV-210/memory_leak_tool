#include <objbase.h>
#include <windows.h>

#include <cstdlib>
#include <cstring>
#include <vector>

#include "scenario.h"
#include "unhooked_crt.h"

// malloc takes its block from HeapAlloc, which must not list the block a second time.
int main() {
    mlt::test::keep(std::malloc(1234));
    mlt::test::keep(HeapAlloc(GetProcessHeap(), 0, 2345));
    // Not seen, so only the HeapAlloc inside the CRT could list it.
    char text[3456] = {};
    std::memset(text, 'a', sizeof(text) - 1);
    mlt::test::keep(mlt::test::unseen_strdup(text));
    // The same for the HeapAlloc inside a Windows DLL.
    mlt::test::keep(CoTaskMemAlloc(4567));

    // Makes mlt's own tables grow, which frees blocks of its private heap under its locks.
    {
        std::vector<void*> blocks;
        for (int index = 0; index < 200000; ++index) {
            blocks.push_back(std::malloc(16));
        }
        for (void* const block : blocks) {
            std::free(block);
        }
    }
    mlt_report();
    return mlt::test::finish();
}
