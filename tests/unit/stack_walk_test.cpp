#include <gtest/gtest.h>

#include <windows.h>

#include <intrin.h>
#include <malloc.h>

#include <algorithm>
#include <cstdint>

#include "core/module_list.h"
#include "runtime/stack_walk.h"

using mlt::core::address_of;
using mlt::core::make_frame;
using mlt::core::StackView;
using mlt::core::unknown_generation;
using mlt::runtime::CodeRange;
using mlt::runtime::find_stack_start;
using mlt::runtime::has_frames;
using mlt::runtime::init_stack_walk;
using mlt::runtime::stack_walk_generation;
using mlt::runtime::walk_stack;

extern "C" int call_with_frame_pointer(std::size_t size, int (*callback)(void*), void* context);

namespace {

constexpr std::uint32_t frame_capacity = 64;
constexpr DWORD test_exception = 0xE0000001;

struct Comparison {
    int compared_count = 0;
    int mismatch_count = 0;
    // Address right after the call in the function that called compare_walks.
    const void* caller = nullptr;
};

// Twice, so the second walk runs on remembered frame sizes.
__declspec(noinline) int compare_walks(void* context) {
    auto& comparison = *static_cast<Comparison*>(context);
    for (int round = 0; round < 2; ++round) {
        const void* walked[frame_capacity];
        void* expected[frame_capacity];
        const std::uint32_t walked_count = walk_stack(CodeRange{}, walked, frame_capacity);
        const std::uint32_t expected_count =
            CaptureStackBackTrace(0, frame_capacity, expected, nullptr);
        // Frame 0 is this function, at two different call sites.
        const bool is_equal = walked_count == expected_count && walked_count > 1 &&
                              std::equal(walked + 1, walked + walked_count, expected + 1);
        ++comparison.compared_count;
        comparison.mismatch_count += is_equal ? 0 : 1;
        comparison.caller = expected[1];
    }
    return 0;
}

__declspec(noinline) int compare_with_alloca(std::size_t size, Comparison& comparison) {
    volatile char* block = static_cast<volatile char*>(_alloca(size));
    block[0] = 0;
    return compare_walks(&comparison) + block[0];
}

bool has_frame_pointer(const void* address) {
    DWORD64 image_base = 0;
    const RUNTIME_FUNCTION* function =
        RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(address), &image_base, nullptr);
    return function != nullptr &&
           (reinterpret_cast<const unsigned char*>(image_base + function->UnwindData)[3] & 0x0f) !=
               0;
}

__declspec(noinline) void compare_in_filter(DWORD exception_code, Comparison& comparison) {
    __try {
        if (exception_code == EXCEPTION_ACCESS_VIOLATION) {
            *static_cast<volatile int*>(nullptr) = 1;
        } else {
            RaiseException(exception_code, 0, 0, nullptr);
        }
    } __except (compare_walks(&comparison), EXCEPTION_EXECUTE_HANDLER) {
        compare_walks(&comparison);
    }
}

__declspec(noinline) void compare_in_finally(Comparison& comparison) {
    __try {
        __try {
            RaiseException(test_exception, 0, 0, nullptr);
        } __finally {
            compare_walks(&comparison);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Moves the stack by a different amount each time before raising.
__declspec(noinline) int raise_at_offset(std::size_t size, DWORD exception_code,
                                         Comparison& comparison) {
    volatile char* block = static_cast<volatile char*>(_alloca(size));
    block[0] = 0;
    compare_in_filter(exception_code, comparison);
    compare_in_finally(comparison);
    return block[0];
}

struct ComparingGuard {
    ~ComparingGuard() { compare_walks(&comparison); }
    Comparison& comparison;
};

__declspec(noinline) void compare_in_catch(int depth, Comparison& comparison) {
    try {
        const ComparingGuard guard{comparison};
        if (depth == 0) {
            throw depth;
        }
        compare_in_catch(depth - 1, comparison);
        throw depth;
    } catch (int) {
        compare_walks(&comparison);
    }
}

using CallBackFn = int (*)(int (*)(void*), void*);

// Returns the address the plugin was called back from, or nullptr when it cannot load.
const void* compare_in_plugin(const wchar_t* file_name, HMODULE& module, Comparison& comparison) {
    module = LoadLibraryW(file_name);
    if (module == nullptr) {
        return nullptr;
    }
    const auto call_back = reinterpret_cast<CallBackFn>(GetProcAddress(module, "call_back"));
    if (call_back == nullptr) {
        return nullptr;
    }
    call_back(&compare_walks, &comparison);
    return comparison.caller;
}

struct PluginExit {
    HMODULE module = nullptr;
    const void* caller = nullptr;
};

int unload_from_inside(void* context) {
    void* frames[2];
    CaptureStackBackTrace(0, 2, frames, nullptr);
    auto& plugin_exit = *static_cast<PluginExit*>(context);
    plugin_exit.caller = frames[1];
    FreeLibraryAndExitThread(plugin_exit.module, 0);
}

// Leaves the thread with a frame of the plugin on its stack while the plugin unloads.
DWORD WINAPI run_plugin_exit(void* context) {
    auto& plugin_exit = *static_cast<PluginExit*>(context);
    plugin_exit.module = LoadLibraryW(L"small_frame_plugin.dll");
    if (plugin_exit.module == nullptr) {
        return 1;
    }
    const auto call_back =
        reinterpret_cast<CallBackFn>(GetProcAddress(plugin_exit.module, "call_back"));
    return static_cast<DWORD>(call_back(&unload_from_inside, context));
}

// Registered after the walker's own callback, so it runs once the cache is already cleared.
void CALLBACK walk_on_unload(ULONG reason, const void*, void* context) {
    constexpr ULONG dll_unloaded = 2;
    if (reason == dll_unloaded) {
        compare_walks(context);
    }
}

void CALLBACK compare_in_apc(ULONG_PTR context) { compare_walks(reinterpret_cast<void*>(context)); }

__declspec(noinline) int run_apc_at_offset(std::size_t size, Comparison& comparison) {
    volatile char* block = static_cast<volatile char*>(_alloca(size));
    block[0] = 0;
    QueueUserAPC(&compare_in_apc, GetCurrentThread(), reinterpret_cast<ULONG_PTR>(&comparison));
    SleepEx(0, TRUE);
    return block[0];
}

// A walk of the caller's stack and where it started.
struct RecordedWalk {
    const std::uintptr_t* return_slot;
    const void* frames[frame_capacity];
    std::uint16_t steps[frame_capacity];
    std::uint32_t depth;

    StackView view(std::uint32_t view_depth) const { return {frames, view_depth, steps}; }
};

// Skips itself, so the walk starts at its own return slot. The next call from the caller overwrites
// that slot, so check must look at it before this returns.
template <typename Check>
__declspec(noinline) void with_recorded_walk(const Check& check) {
    RecordedWalk walk;
    void* own_frames[1];
    CodeRange own_code{};
    walk.return_slot = static_cast<const std::uintptr_t*>(_AddressOfReturnAddress());
    CaptureStackBackTrace(0, 1, own_frames, nullptr);
    DWORD64 image_base = 0;
    const RUNTIME_FUNCTION* const function =
        RtlLookupFunctionEntry(reinterpret_cast<DWORD64>(own_frames[0]), &image_base, nullptr);
    own_code.begin = image_base + function->BeginAddress;
    own_code.end = image_base + function->EndAddress;
    walk.depth = walk_stack(own_code, walk.frames, frame_capacity, walk.steps);
    check(walk);
}

class StackWalk : public testing::Test {
protected:
    static void SetUpTestSuite() { init_stack_walk(); }

    Comparison comparison_;
};

}  // namespace

TEST_F(StackWalk, PlainStackMatches) {
    compare_walks(&comparison_);
    EXPECT_EQ(comparison_.compared_count, 2);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

TEST_F(StackWalk, AllocaMatches) {
    for (const std::size_t size : {16, 64, 1024, 48, 4000}) {
        compare_with_alloca(size, comparison_);
    }
    EXPECT_TRUE(has_frame_pointer(comparison_.caller));
    EXPECT_EQ(comparison_.compared_count, 10);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

TEST_F(StackWalk, FramePointerMatches) {
    for (const std::size_t size : {16, 64, 1024, 48, 4000}) {
        call_with_frame_pointer(size, &compare_walks, &comparison_);
    }
    EXPECT_TRUE(has_frame_pointer(comparison_.caller));
    EXPECT_EQ(comparison_.compared_count, 10);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

TEST_F(StackWalk, SehExceptionMatches) {
    for (const std::size_t size : {16, 512, 32, 2048, 80}) {
        raise_at_offset(size, test_exception, comparison_);
        raise_at_offset(size, EXCEPTION_ACCESS_VIOLATION, comparison_);
    }
    EXPECT_EQ(comparison_.compared_count, 60);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

TEST_F(StackWalk, CppExceptionMatches) {
    for (int depth = 0; depth < 4; ++depth) {
        compare_in_catch(depth, comparison_);
    }
    EXPECT_EQ(comparison_.compared_count, 40);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

// Windows interrupts the thread to run an APC, which leaves a machine frame on the stack.
TEST_F(StackWalk, ApcMatches) {
    for (const std::size_t size : {16, 512, 32, 2048, 80}) {
        run_apc_at_offset(size, comparison_);
    }
    EXPECT_EQ(comparison_.compared_count, 10);
    EXPECT_EQ(comparison_.mismatch_count, 0);
}

TEST_F(StackWalk, OtherDllAtSameAddressMatches) {
    HMODULE small_frame_dll = nullptr;
    const void* first_caller =
        compare_in_plugin(L"small_frame_plugin.dll", small_frame_dll, comparison_);
    ASSERT_NE(first_caller, nullptr);
    ASSERT_TRUE(FreeLibrary(small_frame_dll));
    ASSERT_EQ(GetModuleHandleW(L"small_frame_plugin.dll"), nullptr);

    HMODULE large_frame_dll = nullptr;
    const void* second_caller =
        compare_in_plugin(L"large_frame_plugin.dll", large_frame_dll, comparison_);
    ASSERT_NE(second_caller, nullptr);
    // Same return address, different frame size: a stale entry would show here.
    EXPECT_EQ(second_caller, first_caller);
    EXPECT_EQ(comparison_.compared_count, 4);
    EXPECT_EQ(comparison_.mismatch_count, 0);
    FreeLibrary(large_frame_dll);
}

TEST_F(StackWalk, WalkDuringUnloadLeavesNoStaleSize) {
    using RegisterFn =
        LONG(NTAPI*)(ULONG, void(CALLBACK*)(ULONG, const void*, void*), void*, void**);
    using UnregisterFn = LONG(NTAPI*)(void*);
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    const auto register_notification =
        reinterpret_cast<RegisterFn>(GetProcAddress(ntdll, "LdrRegisterDllNotification"));
    const auto unregister_notification =
        reinterpret_cast<UnregisterFn>(GetProcAddress(ntdll, "LdrUnregisterDllNotification"));
    ASSERT_NE(register_notification, nullptr);
    ASSERT_NE(unregister_notification, nullptr);
    Comparison during_unload;
    void* cookie = nullptr;
    ASSERT_GE(register_notification(0, &walk_on_unload, &during_unload, &cookie), 0);
    PluginExit plugin_exit;
    const HANDLE thread = CreateThread(nullptr, 0, &run_plugin_exit, &plugin_exit, 0, nullptr);
    ASSERT_NE(thread, nullptr);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
    unregister_notification(cookie);
    ASSERT_EQ(GetModuleHandleW(L"small_frame_plugin.dll"), nullptr);
    ASSERT_GT(during_unload.compared_count, 0);

    HMODULE large_frame_dll = nullptr;
    const void* caller = compare_in_plugin(L"large_frame_plugin.dll", large_frame_dll, comparison_);
    ASSERT_NE(caller, nullptr);
    EXPECT_EQ(caller, plugin_exit.caller);
    EXPECT_EQ(comparison_.mismatch_count, 0);
    FreeLibrary(large_frame_dll);
}

TEST_F(StackWalk, SkipsLeadingFramesInRange) {
    const void* walks[2][3] = {};
    CodeRange skipped{};
    // One call site, so both walks start at the same return address.
    for (auto& frames : walks) {
        ASSERT_EQ(walk_stack(skipped, frames, 3), 3u);
        skipped.begin = reinterpret_cast<std::uintptr_t>(frames[0]);
        skipped.end = skipped.begin + 1;
    }
    EXPECT_EQ(walks[1][0], walks[0][1]);
    EXPECT_EQ(walks[1][1], walks[0][2]);
}

TEST_F(StackWalk, KnownFramesAreRecognized) {
    with_recorded_walk([](const RecordedWalk& walk) {
        ASSERT_GT(walk.depth, 4u);
        ASSERT_LT(walk.depth, frame_capacity);
        ASSERT_NE(walk.steps[0], 0);
        EXPECT_TRUE(has_frames(walk.return_slot, walk.view(walk.depth), frame_capacity));
        EXPECT_TRUE(has_frames(walk.return_slot, walk.view(walk.depth), walk.depth));
        EXPECT_TRUE(has_frames(walk.return_slot, walk.view(3), 3));
    });
}

TEST_F(StackWalk, FramesWithAModuleGenerationAreRecognized) {
    with_recorded_walk([](const RecordedWalk& walk) {
        ASSERT_GT(walk.depth, 4u);
        RecordedWalk tagged = walk;
        tagged.frames[0] = make_frame(address_of(walk.frames[0]), 1);
        tagged.frames[3] = make_frame(address_of(walk.frames[3]), unknown_generation);
        EXPECT_TRUE(has_frames(walk.return_slot, tagged.view(walk.depth), walk.depth));
        tagged.frames[3] = make_frame(address_of(walk.frames[3]) + 1, unknown_generation);
        EXPECT_FALSE(has_frames(walk.return_slot, tagged.view(walk.depth), walk.depth));
    });
}

TEST_F(StackWalk, OtherFramesAreNotRecognized) {
    with_recorded_walk([this](const RecordedWalk& walk) {
        ASSERT_GT(walk.depth, 4u);
        ASSERT_TRUE(has_frames(walk.return_slot, walk.view(walk.depth), walk.depth));
        // The stack goes on where these frames end, or has more than a walk would give.
        EXPECT_FALSE(has_frames(walk.return_slot, walk.view(3), 4));
        EXPECT_FALSE(has_frames(walk.return_slot, walk.view(4), 3));
        EXPECT_FALSE(has_frames(walk.return_slot, StackView{walk.frames, 3}, 3));
        const std::uintptr_t* expected_slot = walk.return_slot;
        for (std::uint32_t index = 0; index < walk.depth; ++index) {
            RecordedWalk other = walk;
            other.frames[index] = &comparison_;
            const std::uintptr_t* other_slot = nullptr;
            EXPECT_FALSE(
                has_frames(walk.return_slot, other.view(walk.depth), walk.depth, &other_slot))
                << index;
            EXPECT_EQ(other_slot, expected_slot) << index;
            expected_slot += walk.steps[index];
        }
        // Steps that lead past the end of the stack must not be read from.
        RecordedWalk too_far = walk;
        too_far.steps[walk.depth - 2] = UINT16_MAX;
        const std::uintptr_t* no_slot = walk.return_slot;
        EXPECT_FALSE(has_frames(walk.return_slot, too_far.view(walk.depth), walk.depth, &no_slot));
        EXPECT_EQ(no_slot, nullptr);
    });
}

TEST_F(StackWalk, StackStartIsTheCallerOrTheFirstFrameOutside) {
    with_recorded_walk([this](const RecordedWalk& walk) {
        ASSERT_GT(walk.depth, 4u);
        const auto first_frame = reinterpret_cast<std::uintptr_t>(walk.frames[0]);
        const CodeRange first_code{first_frame, first_frame + 1};
        EXPECT_EQ(find_stack_start(walk.return_slot, CodeRange{}, nullptr), walk.return_slot);
        EXPECT_EQ(find_stack_start(walk.return_slot, first_code, nullptr),
                  walk.return_slot + walk.steps[0]);
        EXPECT_EQ(find_stack_start(walk.return_slot, CodeRange{}, walk.frames[2]),
                  walk.return_slot + walk.steps[0] + walk.steps[1]);
        EXPECT_EQ(find_stack_start(walk.return_slot, CodeRange{}, &comparison_), nullptr);
    });
}

TEST_F(StackWalk, UnknownFrameSizeLeavesNoSteps) {
    int first_step = -1;
    const auto walk_without_steps = [](void* context) {
        with_recorded_walk(
            [context](const RecordedWalk& walk) { *static_cast<int*>(context) = walk.steps[0]; });
        return 0;
    };
    call_with_frame_pointer(64, walk_without_steps, &first_step);
    EXPECT_EQ(first_step, 0);
}

TEST_F(StackWalk, GenerationChangesWithEveryDllLoadAndUnload) {
    const std::uint32_t before_load = stack_walk_generation();
    const HMODULE plugin = LoadLibraryW(L"small_frame_plugin.dll");
    ASSERT_NE(plugin, nullptr);
    const std::uint32_t after_load = stack_walk_generation();
    EXPECT_NE(after_load, before_load);
    FreeLibrary(plugin);
    EXPECT_NE(stack_walk_generation(), after_load);
}
