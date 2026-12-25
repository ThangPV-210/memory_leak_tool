#include "thread_block.h"

namespace {

thread_local mlt::test::ThreadBlock plugin_block;

// Freed by the thread that ends the process. That may be the one of mlt, whose frees still count.
struct GlobalBlock {
    GlobalBlock() : block(std::malloc(48)) {}
    ~GlobalBlock() { std::free(block); }

    void* block;
};

GlobalBlock global_block;

}  // namespace

extern "C" __declspec(dllexport) bool plugin_has_block() { return plugin_block.block != nullptr; }
