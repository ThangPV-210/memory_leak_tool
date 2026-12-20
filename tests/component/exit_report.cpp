#include <cstdlib>
#include "scenario.h"

// Freed by its destructor after main returns, so the exit report must not list it.
struct GlobalBuffer {
    void* block = std::malloc(64);
    ~GlobalBuffer() { std::free(block); }
};

GlobalBuffer global_buffer;

int main() {
    mlt::test::keep(std::malloc(24));
    return mlt::test::finish();
}
