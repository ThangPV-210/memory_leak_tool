#pragma once

#include <cstdint>

namespace mlt::runtime {

struct CodeRange {
    std::uintptr_t begin;
    std::uintptr_t end;
};

// Watches DLL loads and unloads; without this call every walk goes to CaptureStackBackTrace.
void init_stack_walk();
// Same frames as CaptureStackBackTrace, minus the leading ones inside skipped.
// Remembers the frame size of each caller; a stack with any other kind of frame is not walked here.
std::uint32_t walk_stack(CodeRange skipped, const void** frames, std::uint32_t capacity);

}  // namespace mlt::runtime
