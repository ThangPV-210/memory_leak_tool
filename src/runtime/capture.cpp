#include "runtime/capture.h"

#include <psapi.h>

#include <new>

#include "core/stack_depot.h"
#include "runtime/registry.h"
#include "runtime/stack_walk.h"

namespace mlt::runtime {

namespace {

SRWLOCK depot_lock = SRWLOCK_INIT;
core::StackDepot* depot = nullptr;
std::uint32_t capture_depth = 0;
CodeRange self_code{};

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

std::uint32_t capture_stack() {
    if (capture_depth == 0) {
        return core::invalid_stack_id;
    }
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = walk_stack(self_code, frames, capture_depth);
    if (depth == 0) {
        return core::invalid_stack_id;
    }
    // Almost every stack is known already, so most calls never take the lock.
    const std::uint32_t known_id = depot->find(frames, depth);
    if (known_id != core::invalid_stack_id) {
        return known_id;
    }
    AcquireSRWLockExclusive(&depot_lock);
    const std::uint32_t stack_id = depot->intern(frames, depth);
    ReleaseSRWLockExclusive(&depot_lock);
    return stack_id;
}

std::uint32_t stack_count() {
    if (depot == nullptr) {
        return 0;
    }
    AcquireSRWLockShared(&depot_lock);
    const std::uint32_t count = depot->size();
    ReleaseSRWLockShared(&depot_lock);
    return count;
}

std::uint32_t copy_stack(std::uint32_t stack_id, const void** frames, std::uint32_t capacity) {
    if (depot == nullptr) {
        return 0;
    }
    AcquireSRWLockShared(&depot_lock);
    const core::StackView view = depot->get(stack_id);
    const std::uint32_t count = view.depth < capacity ? view.depth : capacity;
    for (std::uint32_t index = 0; index < count; ++index) {
        frames[index] = view.frames[index];
    }
    ReleaseSRWLockShared(&depot_lock);
    return count;
}

bool depot_lock_free() {
    if (!TryAcquireSRWLockExclusive(&depot_lock)) {
        return false;
    }
    ReleaseSRWLockExclusive(&depot_lock);
    return true;
}

}  // namespace mlt::runtime
