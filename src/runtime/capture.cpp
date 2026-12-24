#include "runtime/capture.h"

#include <psapi.h>

#include <new>

#include "core/stack_depot.h"
#include "runtime/registry.h"
#include "runtime/shutdown_lock.h"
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
    // Almost every stack is known already, so most calls never take the lock.
    const std::uint32_t known_id = depot->find(frames + first, depth);
    if (known_id != core::invalid_stack_id) {
        return known_id;
    }
    if (!acquire_lock(depot_lock)) {
        return core::invalid_stack_id;
    }
    const std::uint32_t stack_id = depot->intern(frames + first, depth);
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
    const ULONGLONG deadline = GetTickCount64() + longest_lock_wait_ms;
    const std::uint32_t first_count = depot->size();
    while (!TryAcquireSRWLockExclusive(&depot_lock)) {
        // Busy threads can keep the lock taken all the time, but a second stack proves it moves on.
        if (depot->size() - first_count >= 2) {
            return true;
        }
        if (GetTickCount64() >= deadline) {
            return false;
        }
        Sleep(1);
    }
    ReleaseSRWLockExclusive(&depot_lock);
    return true;
}

}  // namespace mlt::runtime
