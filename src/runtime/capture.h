#pragma once

#include <windows.h>

#include <cstdint>

namespace mlt::runtime {

// Depth 0 turns capture off; every block then lands in invalid_stack_id.
bool init_capture(HMODULE self_module, std::uint32_t stack_depth);
// Captures the caller's stack without mlt's own frames and interns it.
// The stack starts at caller, a return address, when it is among the frames.
std::uint32_t capture_stack(const void* caller = nullptr);

// Gives a return address the module generation that captured frames carry.
const void* tag_frame(const void* frame);

std::uint32_t stack_count();
// Copies at most capacity frames of an interned stack and returns how many were copied.
std::uint32_t copy_stack(std::uint32_t stack_id, const void** frames, std::uint32_t capacity);
// See reclaim_lock; false when a killed thread holds the depot lock.
bool reclaim_depot_lock();
// False when a thread keeps the depot lock and shows no sign of releasing it, see wait_for_lock.
bool wait_for_depot_lock();

}  // namespace mlt::runtime
