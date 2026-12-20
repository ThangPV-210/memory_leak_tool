#include <new.h>

#include <cstdint>
#include <cstdlib>

#include "scenario.h"

extern "C" __declspec(dllimport) void plugin_keep_block();
extern "C" __declspec(dllimport) void plugin_leak_block();

namespace {

// Freed by its destructor inside exit().
struct GlobalBuffer {
    void* block = nullptr;
    ~GlobalBuffer() { std::free(block); }
};

GlobalBuffer global_buffer;

// With new mode 1 the CRT runs this inside its malloc, so exit() starts inside the malloc hook.
int exit_in_new_handler(std::size_t) { std::exit(mlt::test::finish()); }

}  // namespace

int main() {
    plugin_keep_block();
    plugin_leak_block();
    global_buffer.block = std::malloc(64);
    mlt::test::keep(std::malloc(24));
    _set_new_mode(1);
    _set_new_handler(&exit_in_new_handler);
    mlt::test::keep(std::malloc(SIZE_MAX / 2));
    mlt::test::check(false, "new handler did not exit");
    return mlt::test::finish();
}
