#include "runtime/stack_walk.h"

#include <windows.h>

#include <intrin.h>

#include <cstddef>

#include "core/module_list.h"
#include "runtime/dll_notification.h"
#include "runtime/frame_size_cache.h"

namespace mlt::runtime {

namespace {

// Room for the skipped frames when CaptureStackBackTrace does the walk.
constexpr std::uint32_t skip_allowance = 8;
constexpr std::uint64_t address_mask = (std::uint64_t{1} << FrameSizeCache::address_bits) - 1;
// A step counts the stack slots up to the next return address; the top value marks a frame whose
// size can change between calls.
constexpr std::uint64_t variable_step = FrameSizeCache::max_step;

FrameSizeCache frame_cache;
bool cache_enabled = false;

// Another DLL may load at the same address, and a late walk may refill the cache after an unload.
void CALLBACK on_dll_change(ULONG reason, const DllNotificationData*, void*) {
    // Goes first, so whatever else runs here never walks with stale sizes.
    if (reason == dll_loaded || reason == dll_unloaded) {
        frame_cache.forget_all();
    }
}

// False for frame pointers (alloca) and for the frames Windows pushes on an exception.
bool has_fixed_size(DWORD64 image_base, const RUNTIME_FUNCTION* function) {
    constexpr unsigned max_known_version = 2;
    constexpr unsigned push_machine_frame = 10;
    while (true) {
        const auto* info =
            reinterpret_cast<const unsigned char*>(image_base + function->UnwindData);
        const unsigned version = info[0] & 0x07;
        const unsigned flags = info[0] >> 3;
        const std::size_t code_count = info[2];
        const unsigned frame_register = info[3] & 0x0f;
        const unsigned char* codes = info + 4;
        if (version > max_known_version || frame_register != 0) {
            return false;
        }
        // A machine frame is always the last code; a false match only costs speed.
        if (code_count != 0 && (codes[code_count * 2 - 1] & 0x0f) == push_machine_frame) {
            return false;
        }
        if ((flags & UNW_FLAG_CHAININFO) == 0) {
            return true;
        }
        const std::size_t aligned_count = (code_count + 1) & ~std::size_t{1};
        function = reinterpret_cast<const RUNTIME_FUNCTION*>(codes + aligned_count * 2);
    }
}

std::uint64_t unwind_step(DWORD64 image_base, RUNTIME_FUNCTION* function,
                          std::uintptr_t return_address, std::uintptr_t stack_pointer) {
    CONTEXT context{};
    context.Rip = return_address;
    context.Rsp = stack_pointer;
    void* handler_data = nullptr;
    DWORD64 establisher_frame = 0;
    __try {
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, image_base, return_address, function, &context,
                         &handler_data, &establisher_frame, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return variable_step;
    }
    if (context.Rsp <= stack_pointer) {
        return variable_step;
    }
    const std::uint64_t step_bytes = context.Rsp - stack_pointer;
    const std::uint64_t step = step_bytes / sizeof(void*);
    return step_bytes % sizeof(void*) == 0 && step < variable_step ? step : variable_step;
}

std::uint64_t frame_step_of(std::uintptr_t return_address, std::uintptr_t stack_pointer,
                            std::uint64_t generation) {
    if (return_address > address_mask) {
        return variable_step;
    }
    std::uint64_t cached_step = 0;
    if (frame_cache.find(return_address, generation, cached_step)) {
        return cached_step;
    }
    DWORD64 image_base = 0;
    RUNTIME_FUNCTION* function = RtlLookupFunctionEntry(return_address, &image_base, nullptr);
    void* module_base = nullptr;
    // Generated code can change without a DLL unload, so only image code is remembered.
    if (function == nullptr ||
        RtlPcToFileHeader(reinterpret_cast<void*>(return_address), &module_base) == nullptr ||
        reinterpret_cast<DWORD64>(module_base) != image_base) {
        return variable_step;
    }
    const std::uint64_t step =
        has_fixed_size(image_base, function)
            ? unwind_step(image_base, function, return_address, stack_pointer)
            : variable_step;
    frame_cache.store(return_address, generation, step);
    return step;
}

std::uintptr_t stack_base() {
    return static_cast<std::uintptr_t>(__readgsqword(offsetof(NT_TIB, StackBase)));
}

bool contains(CodeRange range, std::uintptr_t address) {
    return address >= range.begin && address < range.end;
}

}  // namespace

void init_stack_walk() { cache_enabled = register_dll_notification(&on_dll_change); }

// Not inlined, so the walk can start from its own return address.
__declspec(noinline) std::uint32_t walk_stack(CodeRange skipped, const void** frames,
                                              std::uint32_t capacity, std::uint16_t* steps) {
    bool can_walk = cache_enabled;
    const std::uint64_t generation = frame_cache.generation();
    std::uint32_t count = 0;
    const std::uintptr_t stack_end = stack_base();
    const auto* return_slot = static_cast<const std::uintptr_t*>(_AddressOfReturnAddress());
    while (can_walk && count < capacity) {
        const std::uintptr_t return_address = *return_slot;
        if (return_address == 0) {
            return count;
        }
        const auto stack_pointer = reinterpret_cast<std::uintptr_t>(return_slot + 1);
        const std::uint64_t step = frame_step_of(return_address, stack_pointer, generation);
        // The next return address must still lie on this stack.
        can_walk = step != variable_step && step * sizeof(void*) <= stack_end - stack_pointer;
        return_slot += step;
        if (count != 0 || !contains(skipped, return_address)) {
            if (steps != nullptr) {
                steps[count] = static_cast<std::uint16_t>(step);
            }
            frames[count++] = reinterpret_cast<const void*>(return_address);
        }
    }
    if (can_walk) {
        return count;
    }

    if (steps != nullptr) {
        steps[0] = 0;
    }
    void* captured[max_walk_depth + skip_allowance];
    const std::uint32_t wanted = capacity < max_walk_depth ? capacity : max_walk_depth;
    const std::uint32_t captured_count =
        CaptureStackBackTrace(1, wanted + skip_allowance, captured, nullptr);
    std::uint32_t first = 0;
    while (first < captured_count &&
           contains(skipped, reinterpret_cast<std::uintptr_t>(captured[first]))) {
        ++first;
    }
    count = 0;
    while (count < wanted && first + count < captured_count) {
        frames[count] = captured[first + count];
        ++count;
    }
    return count;
}

std::uint32_t stack_walk_generation() { return frame_cache.change_count(); }

const std::uintptr_t* find_stack_start(const std::uintptr_t* return_slot, CodeRange skipped,
                                       const void* caller) {
    const std::uint64_t generation = frame_cache.generation();
    const auto* const stack_end = reinterpret_cast<const std::uintptr_t*>(stack_base());
    for (std::uint32_t index = 0; index < caller_allowance && cache_enabled; ++index) {
        const std::uintptr_t return_address = *return_slot;
        const bool is_start = caller != nullptr
                                  ? return_address == reinterpret_cast<std::uintptr_t>(caller)
                                  : !contains(skipped, return_address);
        if (is_start) {
            return return_slot;
        }
        const std::uint64_t step = frame_step_of(
            return_address, reinterpret_cast<std::uintptr_t>(return_slot + 1), generation);
        // The next return address must still lie on this stack.
        if (step == variable_step || step >= static_cast<std::uint64_t>(stack_end - return_slot)) {
            break;
        }
        return_slot += step;
    }
    return nullptr;
}

bool has_frames(const std::uintptr_t* return_slot, const core::StackView& expected,
                std::uint32_t capacity, const std::uintptr_t** other_slot) {
    if (other_slot != nullptr) {
        *other_slot = nullptr;
    }
    if (expected.steps == nullptr || expected.depth > capacity) {
        return false;
    }
    const auto* const stack_end = reinterpret_cast<const std::uintptr_t*>(stack_base());
    for (std::uint32_t index = 0; index < expected.depth; ++index) {
        if (return_slot >= stack_end) {
            return false;
        }
        if (*return_slot != core::address_of(expected.frames[index])) {
            if (other_slot != nullptr) {
                *other_slot = return_slot;
            }
            return false;
        }
        return_slot += expected.steps[index];
    }
    // A shorter stack must also end here.
    return expected.depth == capacity || (return_slot < stack_end && *return_slot == 0);
}

}  // namespace mlt::runtime
