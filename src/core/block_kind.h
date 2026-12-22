#pragma once

#include <cstdint>

namespace mlt::core {

// The call a block came from; calloc and realloc count as malloc.
enum class BlockKind : std::uint8_t {
    malloc_block,
    aligned_malloc_block,
    new_scalar,
    new_array,
    aligned_new_scalar,
    aligned_new_array,
};

// The call that gives a block back.
enum class ReleaseForm : std::uint8_t {
    free_call,
    realloc_call,
    aligned_free_call,
    delete_scalar,
    delete_array,
    aligned_delete_scalar,
    aligned_delete_array,
};

// Ambiguous: a module without the new layer turns new and delete into plain malloc and free.
enum class PairStatus { match, mismatch, ambiguous };

// Aligned blocks need _aligned_free; freeing them as plain ones corrupts the heap.
bool is_aligned(BlockKind kind);
bool is_aligned(ReleaseForm form);
bool is_operator_new(BlockKind kind);
bool is_operator_delete(ReleaseForm form);

PairStatus check_pair(BlockKind kind, ReleaseForm form);

const char* name_of(BlockKind kind);
const char* name_of(ReleaseForm form);

}  // namespace mlt::core
