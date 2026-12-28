#include "runtime/capture.h"

#include <windows.h>

#include <gtest/gtest.h>
#include <intrin.h>
#include <malloc.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include "runtime/registry.h"
#include "runtime/stack_walk.h"

using mlt::runtime::capture_stack;
using mlt::runtime::copy_stack;

namespace {

// The plugin and the function that called it.
constexpr std::uint32_t stack_depth = 2;

using PluginFn = int (*)(int (*callback)(void*), void* context);

struct PluginCall {
    PluginFn plugin = nullptr;
    // When set, this address lies where a plugin frame of that many slots would have ended.
    const void* old_caller = nullptr;
    std::uint16_t old_step = 0;

    std::uintptr_t* return_slot = nullptr;
    const void* caller = nullptr;
    std::uint16_t plugin_step = 0;
    const void* recorded_caller = nullptr;
};

__declspec(noinline) int capture_in_plugin(void* context) {
    auto& call = *static_cast<PluginCall*>(context);
    call.return_slot = static_cast<std::uintptr_t*>(_AddressOfReturnAddress());
    // One frame more, because this walk also sees this function.
    const void* frames[stack_depth + 1] = {};
    std::uint16_t steps[stack_depth + 1] = {};
    if (mlt::runtime::walk_stack({}, frames, stack_depth + 1, steps) == stack_depth + 1 &&
        steps[0] != 0) {
        call.caller = frames[2];
        call.plugin_step = steps[1];
    }
    // The slot is in the padding of the larger plugin frame.
    volatile std::uintptr_t* const old_slot = call.return_slot + call.old_step;
    const std::uintptr_t kept_value = *old_slot;
    if (call.old_caller != nullptr) {
        *old_slot = reinterpret_cast<std::uintptr_t>(call.old_caller);
    }
    const std::uint32_t stack_id = capture_stack();
    *old_slot = kept_value;
    const void* recorded[stack_depth] = {};
    if (copy_stack(stack_id, recorded, stack_depth) == stack_depth) {
        call.recorded_caller = recorded[1];
    }
    return 0;
}

// Two callers with equal frames, told apart only by their return address.
template <int tag>
__declspec(noinline) int call_plugin(PluginCall& call) {
    return call.plugin(&capture_in_plugin, &call) + tag;
}

using CallerFn = int (*)(PluginCall& call);

__declspec(noinline) int call_at_offset(std::size_t offset, CallerFn caller, PluginCall& call) {
    volatile char* const block = static_cast<char*>(_alloca(offset));
    block[0] = 0;
    return caller(call) + block[0];
}

class Plugin {
public:
    explicit Plugin(const wchar_t* name) : module_(LoadLibraryW(name)) {
        function_ = reinterpret_cast<PluginFn>(
            reinterpret_cast<void*>(GetProcAddress(module_, "call_back")));
    }
    ~Plugin() { FreeLibrary(module_); }
    Plugin(const Plugin&) = delete;
    Plugin& operator=(const Plugin&) = delete;

    // Moves the stack so that the plugin returns through target_slot.
    PluginCall call(CallerFn caller, const std::uintptr_t* target_slot,
                    const PluginCall& old_call = {}) const {
        constexpr std::size_t probe_offset = 16;
        PluginCall probe;
        probe.plugin = function_;
        call_at_offset(probe_offset, caller, probe);
        PluginCall call;
        call.plugin = function_;
        call.old_caller = old_call.caller;
        call.old_step = old_call.plugin_step;
        const auto distance = static_cast<std::size_t>(probe.return_slot - target_slot);
        call_at_offset(probe_offset + distance * sizeof(void*), caller, call);
        return call;
    }

private:
    HMODULE module_;
    PluginFn function_;
};

// Both plugins load at the same address; the frame of the second one is larger. A return address
// left in it makes the stack look like one of the first plugin.
class CaptureAfterDllChange : public testing::Test {
protected:
    static void SetUpTestSuite() {
        ASSERT_TRUE(mlt::runtime::init_registry());
        // The test plays the part of mlt.dll, so every stack starts in the plugin.
        ASSERT_TRUE(mlt::runtime::init_capture(GetModuleHandleW(nullptr), stack_depth));
    }

    void SetUp() override {
        // Far below every frame of the test, with the last bits of a slot that a call pushes.
        const auto here = reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
        target_slot_ =
            reinterpret_cast<const std::uintptr_t*>(((here - 0x4000) & ~std::uintptr_t{15}) + 8);
        const Plugin small_plugin(L"small_frame_plugin.dll");
        small_call_ = small_plugin.call(&call_plugin<1>, target_slot_);
        ASSERT_EQ(small_call_.return_slot, target_slot_);
        ASSERT_NE(small_call_.caller, nullptr);
        ASSERT_EQ(small_call_.recorded_caller, small_call_.caller);
    }

    void expect_right_stack(const Plugin& large_plugin) const {
        const PluginCall call = large_plugin.call(&call_plugin<2>, target_slot_, small_call_);
        ASSERT_EQ(call.return_slot, target_slot_);
        ASSERT_GT(call.plugin_step, small_call_.plugin_step);
        ASSERT_NE(call.caller, small_call_.caller);
        EXPECT_EQ(call.recorded_caller, call.caller);
    }

    const std::uintptr_t* target_slot_ = nullptr;
    PluginCall small_call_;
};

}  // namespace

TEST_F(CaptureAfterDllChange, GuessFromTheOldDllIsNotTaken) {
    const Plugin large_plugin(L"large_frame_plugin.dll");
    expect_right_stack(large_plugin);
}

TEST_F(CaptureAfterDllChange, KnownStackWithOldStepsIsNotGuessed) {
    const Plugin large_plugin(L"large_frame_plugin.dll");
    // The same frames as with the small plugin, so the depot keeps the steps of that one.
    const PluginCall same_frames = large_plugin.call(&call_plugin<1>, target_slot_);
    ASSERT_EQ(same_frames.return_slot, target_slot_);
    ASSERT_EQ(same_frames.caller, small_call_.caller);
    expect_right_stack(large_plugin);
}
