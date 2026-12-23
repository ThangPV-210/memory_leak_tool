#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::core {

// Who holds a heap block that a module with a static CRT (/MT, /MTd) allocated.
enum class BlockOwner : std::uint8_t { unknown, user, crt };

// What the debug heap of a /MTd module puts in front of a block.
struct DebugBlock {
    std::size_t user_size;
    BlockOwner owner;
};

// Header and trailing guard bytes that the debug heap adds to each request.
constexpr std::size_t debug_block_overhead = 52;

// Reads a whole heap block of the given size; false when it has no valid debug header.
bool parse_debug_block(const void* block, std::size_t size, DebugBlock& parsed);

// Where a function from a PDB comes from.
enum class CodeOrigin {
    unknown,
    allocator,
    // STL and Windows headers, compiled into the module that includes them.
    header,
    crt,
    // CRT code that calls back into user code.
    runner,
    user,
};

struct CodeFrame {
    std::string_view function;
    std::string_view file;
};

CodeOrigin origin_of(const CodeFrame& frame);

// Walks the frames of one block, innermost first, until its owner is known.
class OwnerSearch {
public:
    // calls_next is false when the frame's call does not lead to the frame before it: a tail call
    // has removed a frame in between, maybe one of the user's. Returns true once decided.
    bool add(const CodeFrame& frame, bool calls_next);
    // False once calls_next no longer matters.
    bool needs_call_check() const { return !has_entry_ && !lost_frame_; }
    // The stack ended, or left the module.
    BlockOwner finish();

private:
    bool decide(BlockOwner owner);

    CodeFrame entry_{};  // The outermost CRT function so far.
    bool has_entry_ = false;
    bool lost_frame_ = false;
    bool is_decided_ = false;
    BlockOwner owner_ = BlockOwner::unknown;
};

}  // namespace mlt::core
