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
// steps, when given, needs the same room. It gets how many stack slots each frame is from the next,
// or 0 as the first one when CaptureStackBackTrace did the walk.
std::uint32_t walk_stack(CodeRange skipped, const void** frames, std::uint32_t capacity,
                         std::uint16_t* steps = nullptr);

// Changes when a DLL loads or unloads. Read it before a walk; its steps count only while it stays.
std::uint32_t stack_walk_generation();
// The slot with the return address of the first frame that belongs in a stack: the one of caller,
// or the first outside skipped when caller is null. Null when it takes walk_stack to tell.
// return_slot is the _AddressOfReturnAddress() of a function that has not returned.
const std::uintptr_t* find_stack_start(const std::uintptr_t* return_slot, CodeRange skipped,
                                       const void* caller);
// True only when walking at most capacity frames from return_slot gives exactly these. The steps
// must be those of the current generation, so the module of a frame is not checked, only its
// address. Much faster than that walk: the CPU compares the frames side by side, as it need not
// read one to find the next. other_slot, when given, gets the slot of the first other frame, or
// null when there is none to read.
bool has_frames(const std::uintptr_t* return_slot, const core::StackView& expected,
                std::uint32_t capacity, const std::uintptr_t** other_slot = nullptr);

}  // namespace mlt::runtime
