#include <cstdlib>

namespace {

// Freed by its destructor when the DLL detaches, after the exe's own globals are gone.
struct GlobalBuffer {
    void* block = nullptr;
    ~GlobalBuffer() { std::free(block); }
};

GlobalBuffer global_buffer;

}  // namespace

extern "C" __declspec(dllexport) void plugin_keep_block() { global_buffer.block = std::malloc(48); }
