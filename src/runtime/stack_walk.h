#pragma once

#include <cstdint>

#include "core/stack_depot.h"

namespace mlt::runtime {

// Room for the frames of operator new above its caller.
constexpr std::uint32_t caller_allowance = 8;
constexpr std::uint32_t max_walk_depth = core::max_stack_depth + caller_allowance;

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
