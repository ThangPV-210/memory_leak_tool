#include <windows.h>

#include <cstdlib>

#ifdef IMPORT_MLT
#include <mlt/mlt.h>
#endif

namespace {

// Enough blocks to reach every registry shard.
constexpr int block_count = 4096;

struct GlobalBlocks {
    void* volatile blocks[block_count] = {};
    ~GlobalBlocks();
};

GlobalBlocks global_blocks;
// Never freed: a real leak inside the DLL.
void* volatile leaked_block = nullptr;

// Runs after ExitProcess killed the other threads, so it meets the orphaned lock.
GlobalBlocks::~GlobalBlocks() {
    for (void* block : blocks) {
        std::free(block);
    }
    for (int index = 0; index < block_count; ++index) {
        void* volatile block = std::malloc(48);
        std::free(block);
    }
    constexpr char message[] = "SCENARIO OK\n";
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1, &written, nullptr);
}

}  // namespace

extern "C" __declspec(dllexport) void plugin_fill_blocks() {
#ifdef IMPORT_MLT
    // An import of mlt.dll makes this DLL detach before it.
    mlt_version();
#endif
    leaked_block = std::malloc(40);
    for (void* volatile& block : global_blocks.blocks) {
        block = std::malloc(48);
    }
}
