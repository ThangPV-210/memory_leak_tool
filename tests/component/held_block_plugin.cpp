#include <cstdlib>

namespace {

struct HeldBlock {
    void* const block = std::malloc(48);
    ~HeldBlock() { std::free(block); }
};

HeldBlock held_block;

}  // namespace

extern "C" __declspec(dllexport) void* plugin_held_block() { return held_block.block; }
