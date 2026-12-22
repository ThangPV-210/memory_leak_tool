#pragma once

#include <windows.h>

#include <cstdint>

namespace mlt::runtime {

// Depth 0 turns capture off; every block then lands in invalid_stack_id.
bool init_capture(HMODULE self_module, std::uint32_t stack_depth);
// Captures the caller's stack without mlt's own frames and interns it.
// The stack starts at caller, a return address, when it is among the frames.
std::uint32_t capture_stack(const void* caller = nullptr);

std::uint32_t stack_count();
// Copies at most capacity frames of an interned stack and returns how many were copied.
std::uint32_t copy_stack(std::uint32_t stack_id, const void** frames, std::uint32_t capacity);
// True when the depot lock is free; only meaningful once every other thread is gone.
bool depot_lock_free();

}  // namespace mlt::runtime
