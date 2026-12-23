#include <windows.h>

#include <cstdlib>

namespace {

// Enough blocks to reach every registry shard.
constexpr int block_count = 4096;
// More levels than a stack keeps frames, so both deletes below have the same stack.
constexpr int delete_levels = 20;

volatile int finished_deletes = 0;

__declspec(noinline) void delete_at_level(int levels_left, int* block) {
    if (levels_left == 0) {
        delete block;
    } else {
        delete_at_level(levels_left - 1, block);
    }
    finished_deletes = finished_deletes + 1;
}

// Runs after ExitProcess killed the thread that holds an mlt lock.
struct GlobalBlocks {
    int* mismatched_block = nullptr;
    char* volatile blocks[block_count] = {};
    ~GlobalBlocks() {
        // Only the stack kept in the depot tells whether this malloc and delete are a mismatch.
        delete_at_level(delete_levels, mismatched_block);
        // Looks for an array that starts just before the pointer, in the shard of every block.
        for (char* block : blocks) {
            std::free(block + sizeof(std::size_t));
        }
        constexpr char message[] = "SCENARIO OK\n";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), message, sizeof(message) - 1, &written, nullptr);
    }
};

GlobalBlocks global_blocks;

}  // namespace

extern "C" __declspec(dllexport) void plugin_fill_blocks() {
    // A stack that mlt knows already needs no depot lock when it comes again.
    delete_at_level(delete_levels, new int);
    global_blocks.mismatched_block = static_cast<int*>(std::malloc(sizeof(int)));
    for (char* volatile& block : global_blocks.blocks) {
        block = static_cast<char*>(std::malloc(48));
    }
}
