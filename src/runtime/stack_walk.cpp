#include "runtime/stack_walk.h"

#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <cstddef>

#include "core/stack_depot.h"
#include "runtime/fill_tracker.h"

namespace mlt::runtime {

namespace {

// Room for the skipped frames when CaptureStackBackTrace does the walk.
constexpr std::uint32_t skip_allowance = 8;
constexpr unsigned cache_bits = 16;
constexpr std::size_t cache_capacity = std::size_t{1} << cache_bits;
constexpr unsigned address_bits = 48;
constexpr std::uint64_t address_mask = (std::uint64_t{1} << address_bits) - 1;
// Sizes count 8-byte units; the top value marks a frame whose size can change between calls.
constexpr std::uint64_t variable_size = 0xffff;

constexpr ULONG dll_loaded = 1;
constexpr ULONG dll_unloaded = 2;
using DllNotificationFn = void(CALLBACK*)(ULONG reason, const void* data, void* context);
using RegisterDllNotificationFn = LONG(NTAPI*)(ULONG flags, DllNotificationFn callback,
                                               void* context, void** cookie);

// Address and size share one word, so readers never see half an entry.
std::atomic<std::uint64_t> frame_cache[cache_capacity];
FillTracker cache_fills;
bool cache_enabled = false;

void forget_frame_sizes() {
    if (!cache_fills.take_needs_clear()) {
        return;
    }
    for (std::atomic<std::uint64_t>& slot : frame_cache) {
        slot.store(0, std::memory_order_relaxed);
    }
}

// Another DLL may load at the same address, and a late walk may refill the cache after an unload.
void CALLBACK on_dll_change(ULONG reason, const void*, void*) {
    // Goes first, so whatever else runs here never walks with stale sizes.
    if (reason == dll_loaded || reason == dll_unloaded) {
        forget_frame_sizes();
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
        // A machine frame is always the last code; operand bytes that look like one only cost
        // speed.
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

std::uint64_t unwind_size(DWORD64 image_base, RUNTIME_FUNCTION* function,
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
        return variable_size;
    }
    if (context.Rsp <= stack_pointer) {
        return variable_size;
    }
    const std::uint64_t frame_bytes = context.Rsp - stack_pointer - sizeof(void*);
    return frame_bytes % 8 == 0 && frame_bytes / 8 < variable_size ? frame_bytes / 8
                                                                   : variable_size;
}

std::uint64_t frame_size_of(std::uintptr_t return_address, std::uintptr_t stack_pointer) {
    if (return_address > address_mask) {
        return variable_size;
    }
    // Fibonacci hashing: one multiply per frame.
    std::atomic<std::uint64_t>& slot =
        frame_cache[(return_address * 0x9e3779b97f4a7c15ULL) >> (64 - cache_bits)];
    const std::uint64_t cached = slot.load(std::memory_order_relaxed);
    if ((cached & address_mask) == return_address) {
        return cached >> address_bits;
    }
    DWORD64 image_base = 0;
    RUNTIME_FUNCTION* function = RtlLookupFunctionEntry(return_address, &image_base, nullptr);
    void* module_base = nullptr;
    // Generated code can change without a DLL unload, so only image code is remembered.
    if (function == nullptr ||
        RtlPcToFileHeader(reinterpret_cast<void*>(return_address), &module_base) == nullptr ||
        reinterpret_cast<DWORD64>(module_base) != image_base) {
        return variable_size;
    }
    const std::uint64_t size =
        has_fixed_size(image_base, function)
            ? unwind_size(image_base, function, return_address, stack_pointer)
            : variable_size;
    cache_fills.begin_fill();
    slot.store((size << address_bits) | return_address, std::memory_order_relaxed);
    cache_fills.end_fill();
    return size;
}

bool contains(CodeRange range, std::uintptr_t address) {
    return address >= range.begin && address < range.end;
}

}  // namespace

void init_stack_walk() {
    const auto register_notification = reinterpret_cast<RegisterDllNotificationFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
    void* cookie = nullptr;
    cache_enabled = register_notification != nullptr &&
                    register_notification(0, &on_dll_change, nullptr, &cookie) >= 0;
}

// Not inlined, so the walk can start from its own return address.
__declspec(noinline) std::uint32_t walk_stack(CodeRange skipped, const void** frames,
                                              std::uint32_t capacity) {
    bool can_walk = cache_enabled;
    std::uint32_t count = 0;
    const auto stack_base = static_cast<std::uintptr_t>(__readgsqword(offsetof(NT_TIB, StackBase)));
    const auto* return_slot = static_cast<const std::uintptr_t*>(_AddressOfReturnAddress());
    while (can_walk && count < capacity) {
        const std::uintptr_t return_address = *return_slot;
        if (return_address == 0) {
            return count;
        }
        const auto stack_pointer = reinterpret_cast<std::uintptr_t>(return_slot + 1);
        const std::uint64_t frame_size = frame_size_of(return_address, stack_pointer);
        // The next return address must still lie on this stack.
        can_walk = frame_size != variable_size &&
                   (frame_size + 1) * sizeof(void*) <= stack_base - stack_pointer;
        return_slot += 1 + frame_size;
        if (count != 0 || !contains(skipped, return_address)) {
            frames[count++] = reinterpret_cast<const void*>(return_address);
        }
    }
    if (can_walk) {
        return count;
    }

    void* captured[core::max_stack_depth + skip_allowance];
    const std::uint32_t wanted =
        capacity < core::max_stack_depth ? capacity : core::max_stack_depth;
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

}  // namespace mlt::runtime
