#include <cstdlib>

#include "scenario.h"

namespace {

void* volatile block = nullptr;

}  // namespace

// The free of a static CRT is a HeapFree to mlt, which must not call these pairs wrong.
int main() {
    block = new int(1);
    delete static_cast<int*>(block);
    block = std::malloc(24);
    std::free(block);
    block = new int(1);
    std::free(block);
    block = std::malloc(24);
    ::operator delete(block);
    block = std::malloc(24);
    block = std::realloc(block, 48);
    std::free(block);
    mlt_report();
    return mlt::test::finish();
}
