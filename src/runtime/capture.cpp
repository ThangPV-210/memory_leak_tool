#include "runtime/capture.h"

#include <psapi.h>

#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <new>

#include "core/stack_depot.h"
#include "runtime/modules.h"
#include "runtime/registry.h"
#include "runtime/shutdown_lock.h"
#include "runtime/stack_walk.h"

namespace mlt::runtime {

namespace {

SRWLOCK depot_lock = SRWLOCK_INIT;
core::StackDepot* depot = nullptr;
std::uint32_t capture_depth = 0;
CodeRange self_code{};

// Guesses the stack of an allocation from where it starts. The high half of an entry is the
// generation in which the steps of the stack were right, the low half the stack id. A wrong guess
// only costs time, so threads share the entries without a lock.
constexpr unsigned recent_stack_bits = 14;
std::atomic<std::uint64_t> recent_stacks[std::size_t{1} << recent_stack_bits];

// The slot tells apart paths that reach the same call, such as the one in operator new.
// other_frame does the same for stacks that differ further up.
std::atomic<std::uint64_t>& recent_stack_at(const std::uintptr_t* return_slot,
                                            std::uintptr_t other_frame = 0) {
    constexpr std::uint64_t multiplier = 0x9e3779b97f4a7c15ULL;
    const std::uint64_t key = *return_slot ^
                              _rotl64(reinterpret_cast<std::uintptr_t>(return_slot), 32) ^
                              _rotl64(other_frame, 16);
    return recent_stacks[(key * multiplier) >> (64 - recent_stack_bits)];
}

LockProgress depot_progress() {
    return {[](const void* stacks) -> std::uint64_t {
                return static_cast<const core::StackDepot*>(stacks)->size();
            },
            depot};
}

struct WalkedStack {
    std::uint32_t id;
    // True when the depot has the steps of this walk.
    bool has_steps;
};

WalkedStack walk_and_store(const void* caller) {
    // The frames above caller come first, so make room for them.
    const std::uint32_t walk_depth = capture_depth + (caller != nullptr ? caller_allowance : 0);
    const void* frames[max_walk_depth];
    std::uint16_t steps[max_walk_depth];
    const std::uint32_t walked = walk_stack(self_code, frames, walk_depth, steps);
    std::uint32_t first = 0;
    for (std::uint32_t index = 0; caller != nullptr && index < walked; ++index) {
        if (frames[index] == caller) {
            first = index;
            break;
        }
    }
    const std::uint32_t available = walked - first;
    const std::uint32_t depth = available < capture_depth ? available : capture_depth;
    if (depth == 0) {
        return {core::invalid_stack_id, false};
    }
    const std::uint16_t* const walked_steps = steps[0] != 0 ? steps + first : nullptr;
    const core::ModuleList& modules = module_list();
    if (modules.needs_tags()) {
        for (std::uint32_t index = first; index < first + depth; ++index) {
            frames[index] = modules.tag_frame(frames[index]);
        }
    }
    // Almost every stack is known already, so most calls never take the lock.
    std::uint32_t stack_id = depot->find(frames + first, depth);
    if (stack_id == core::invalid_stack_id) {
        if (!acquire_lock(depot_lock, depot_progress())) {
            return {core::invalid_stack_id, false};
        }
        stack_id = depot->intern(frames + first, depth, walked_steps);
        ReleaseSRWLockExclusive(&depot_lock);
    }
    // They differ when another DLL was loaded at the address of an old one.
    const std::uint16_t* const stored_steps = depot->get(stack_id).steps;
    const bool has_steps = walked_steps != nullptr && stored_steps != nullptr &&
                           std::equal(walked_steps, walked_steps + depth, stored_steps);
    return {stack_id, has_steps};
}

}  // namespace

bool init_capture(HMODULE self_module, std::uint32_t stack_depth) {
    MODULEINFO self_info{};
    if (!K32GetModuleInformation(GetCurrentProcess(), self_module, &self_info, sizeof(self_info))) {
        return false;
    }
    self_code.begin = reinterpret_cast<std::uintptr_t>(self_info.lpBaseOfDll);
    self_code.end = self_code.begin + self_info.SizeOfImage;
    capture_depth = stack_depth < core::max_stack_depth ? stack_depth : core::max_stack_depth;
    if (capture_depth == 0) {
        return true;
    }
    const core::RawAllocator allocator = heap_allocator();
    void* storage = allocator.allocate(sizeof(core::StackDepot), allocator.context);
    if (storage == nullptr) {
        return false;
    }
    depot = new (storage) core::StackDepot(allocator);
    init_stack_walk();
    return true;
}

// Not inlined, so the search can start from its own return address.
__declspec(noinline) std::uint32_t capture_stack(const void* caller) {
    if (capture_depth == 0) {
        return core::invalid_stack_id;
    }
    const std::uint32_t generation = stack_walk_generation();
    const std::uintptr_t* const return_slot = find_stack_start(
        static_cast<const std::uintptr_t*>(_AddressOfReturnAddress()), self_code, caller);
    if (return_slot == nullptr) {
        return walk_and_store(caller).id;
    }
    std::atomic<std::uint64_t>* recent_stack = &recent_stack_at(return_slot);
    // A second guess, so that two stacks in turn do not push each other out.
    for (int guess = 0; guess < 2; ++guess) {
        const std::uint64_t recent = recent_stack->load(std::memory_order_relaxed);
        if (recent >> 32 != generation) {
            break;
        }
        const auto recent_id = static_cast<std::uint32_t>(recent);
        const std::uintptr_t* other_slot = nullptr;
        if (has_frames(return_slot, depot->get(recent_id), capture_depth, &other_slot)) {
            return recent_id;
        }
        if (guess == 0 && other_slot != nullptr) {
            recent_stack = &recent_stack_at(return_slot, *other_slot);
        }
    }
    const WalkedStack walked = walk_and_store(caller);
    if (walked.has_steps) {
        recent_stack->store(std::uint64_t{generation} << 32 | walked.id, std::memory_order_relaxed);
    }
    return walked.id;
}

const void* tag_frame(const void* frame) {
    const core::ModuleList& modules = module_list();
    return modules.needs_tags() ? modules.tag_frame(frame) : frame;
}

std::uint32_t stack_count() { return depot == nullptr ? 0 : depot->size(); }

std::uint32_t copy_stack(std::uint32_t stack_id, const void** frames, std::uint32_t capacity) {
    if (depot == nullptr) {
        return 0;
    }
    // Lock-free: free hooks call this at exit too, when a killed thread may hold the lock.
    const core::StackView view = depot->get(stack_id);
    const std::uint32_t count = view.depth < capacity ? view.depth : capacity;
    for (std::uint32_t index = 0; index < count; ++index) {
        frames[index] = view.frames[index];
    }
    return count;
}

bool reclaim_depot_lock() { return reclaim_lock(depot_lock); }

bool wait_for_depot_lock() {
    if (depot == nullptr) {
        return true;
    }
    return is_lock_alive(depot_lock, depot_progress(), &tracking_activity);
}

}  // namespace mlt::runtime
