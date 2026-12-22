#include "runtime/capture.h"

#include <psapi.h>

#include <new>

#include "core/stack_depot.h"
#include "runtime/registry.h"

namespace mlt::runtime {

namespace {

// Room for the hook frames that are dropped before interning.
constexpr std::uint32_t self_frame_allowance = 8;

SRWLOCK depot_lock = SRWLOCK_INIT;
core::StackDepot* depot = nullptr;
std::uint32_t capture_depth = 0;
std::uintptr_t self_begin = 0;
std::uintptr_t self_end = 0;

bool is_self_frame(const void* frame) {
    const auto address = reinterpret_cast<std::uintptr_t>(frame);
    return address >= self_begin && address < self_end;
}

}  // namespace

bool init_capture(HMODULE self_module, std::uint32_t stack_depth) {
    MODULEINFO self_info{};
    if (!K32GetModuleInformation(GetCurrentProcess(), self_module, &self_info, sizeof(self_info))) {
        return false;
    }
    self_begin = reinterpret_cast<std::uintptr_t>(self_info.lpBaseOfDll);
    self_end = self_begin + self_info.SizeOfImage;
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
    return true;
}

std::uint32_t capture_stack() {
    if (capture_depth == 0) {
        return core::invalid_stack_id;
    }
    void* frames[core::max_stack_depth + self_frame_allowance];
    const std::uint32_t captured = CaptureStackBackTrace(
        0, static_cast<DWORD>(capture_depth + self_frame_allowance), frames, nullptr);
    std::uint32_t first = 0;
    while (first < captured && is_self_frame(frames[first])) {
        ++first;
    }
    const std::uint32_t available = captured - first;
    const std::uint32_t depth = available < capture_depth ? available : capture_depth;
    if (depth == 0) {
        return core::invalid_stack_id;
    }
    // Almost every stack is known already, so most calls never take the lock.
    const std::uint32_t known_id = depot->find(frames + first, depth);
    if (known_id != core::invalid_stack_id) {
        return known_id;
    }
    AcquireSRWLockExclusive(&depot_lock);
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
