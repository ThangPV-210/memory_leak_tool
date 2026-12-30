#pragma once

#include <cstdint>

#include "core/aggregator.h"

namespace mlt::runtime {

class SymbolSession;

// What to do right before the blocks are read.
enum class ScanGate {
    leave,
    // Close the exit gate, so no thread changes the records during the scan.
    close,
    // The same for a caller that is still inside a hook.
    close_in_hook,
    // close_gate_early has closed it.
    closed,
};

// Every live block, sorted by who holds it. Only blocks of a static CRT leave the first list.
struct LeakLists {
    LeakLists();

    // The program's own.
    core::Aggregator leaks;
    // The program's or its static CRT's.
    core::Aggregator unsure;
    // From before the global constructors of an exe whose symbols are missing.
    core::Aggregator before_start;
    // Held by a static CRT.
    core::Aggregator crt;
    // A record may have outlived its block.
    bool has_missed_drop = false;
    // Known blocks that threads allocated after the gate closed. The lists lack them.
    std::size_t missed_alloc_count = 0;
    // Without one, every block goes to the first list.
    bool has_static_modules = false;
};

// Closes the gate as ScanGate::close and ScanGate::close_in_hook do, but some time before the scan.
void close_gate_early(bool caller_in_hook);
// Later blocks belong to DLLs that a thread still loads during the exit, not to the leaks.
void ignore_blocks_after(std::uint64_t seq);

// Null symbols, or a module without its PDB, leave the blocks of a release CRT unsure.
// Returns false when out of memory.
bool collect_leaks(LeakLists& lists, SymbolSession* symbols, ScanGate gate = ScanGate::leave);

}  // namespace mlt::runtime
