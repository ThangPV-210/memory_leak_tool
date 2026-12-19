#include <cstdlib>

namespace {

// Freed by its destructor when the DLL detaches, after the exe's own globals are gone.
struct GlobalBuffer {
    void* block = nullptr;
    ~GlobalBuffer() { std::free(block); }
};

GlobalBuffer global_buffer;
// Never freed: a real leak inside the DLL.
void* volatile leaked_block = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_keep_block() { global_buffer.block = std::malloc(48); }

extern "C" __declspec(dllexport) void plugin_leak_block() { leaked_block = std::malloc(40); }
