#include <cstdlib>

#include "scenario.h"

int main() {
    void* const block = std::malloc(48);
    mlt::test::keep(block);
    std::free(block);
    std::free(mlt::test::kept_block);
    std::_Exit(mlt::test::finish());
}
