#include "runtime/capture.h"

#include <psapi.h>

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

LockProgress depot_progress() {
    return {[](const void* stacks) -> std::uint64_t {
                return static_cast<const core::StackDepot*>(stacks)->size();
            },
            depot};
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

std::uint32_t capture_stack(const void* caller) {
    if (capture_depth == 0) {
        return core::invalid_stack_id;
    }
    // The frames above caller come first, so make room for them.
    const std::uint32_t walk_depth = capture_depth + (caller != nullptr ? caller_allowance : 0);
    const void* frames[max_walk_depth];
    const std::uint32_t walked = walk_stack(self_code, frames, walk_depth);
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
        return core::invalid_stack_id;
    }
    const core::ModuleList& modules = module_list();
    if (modules.needs_tags()) {
        for (std::uint32_t index = first; index < first + depth; ++index) {
            frames[index] = modules.tag_frame(frames[index]);
        }
    }
    // Almost every stack is known already, so most calls never take the lock.
    const std::uint32_t known_id = depot->find(frames + first, depth);
    if (known_id != core::invalid_stack_id) {
        return known_id;
    }
    if (!acquire_lock(depot_lock, depot_progress())) {
        return core::invalid_stack_id;
    }
    const std::uint32_t stack_id = depot->intern(frames + first, depth);
    ReleaseSRWLockExclusive(&depot_lock);
    return stack_id;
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
