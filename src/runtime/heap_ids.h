#pragma once

#include <windows.h>

#include <cstdint>

#include "core/heap_table.h"

namespace mlt::runtime {

// Runs in DllMain; without its table every heap stays unknown.
void init_heap_ids();
// Numbers the heap on first use; unknown_heap_id when that fails.
std::uint16_t heap_id_of(HANDLE heap);
bool is_id_of_heap(std::uint16_t heap_id, HANDLE heap);

// Returns false when no tracked block can name the heap; end_heap_destroy must follow otherwise.
bool begin_heap_destroy(HANDLE heap);
// Drops the records of the heap's blocks, or leaves everything as it was when the call failed.
void end_heap_destroy(HANDLE heap, bool destroyed);

}  // namespace mlt::runtime
