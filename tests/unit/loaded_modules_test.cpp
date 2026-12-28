#include <gtest/gtest.h>

#include <windows.h>

#include "runtime/loaded_modules.h"
#include "test_allocator.h"

using mlt::runtime::LoadedModules;
using mlt::test::CountingAllocator;

namespace {

bool holds(const LoadedModules& loaded, HMODULE module) {
    for (std::size_t index = 0; index < loaded.size(); ++index) {
        if (loaded[index] == module) {
            return true;
        }
    }
    return false;
}

}  // namespace

TEST(LoadedModules, GrowsUntilEveryModuleFits) {
    CountingAllocator allocator;
    {
        LoadedModules loaded;
        ASSERT_TRUE(loaded.reserve(allocator.raw(), 1));
        EXPECT_GT(allocator.total_allocations, 1u);
        ASSERT_TRUE(loaded.read());
        EXPECT_GE(loaded.capacity(), 2 * loaded.size());
        EXPECT_TRUE(holds(loaded, GetModuleHandleW(nullptr)));
        EXPECT_TRUE(holds(loaded, GetModuleHandleW(L"ntdll.dll")));
        EXPECT_EQ(allocator.live_blocks, 1u);
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}

TEST(LoadedModules, ReadsLaterModulesWithoutAllocating) {
    CountingAllocator allocator;
    LoadedModules loaded;
    ASSERT_TRUE(loaded.reserve(allocator.raw(), 1));
    allocator.should_fail = true;
    const HMODULE plugin = LoadLibraryW(L"small_frame_plugin.dll");
    ASSERT_NE(plugin, nullptr);
    EXPECT_TRUE(loaded.read());
    EXPECT_TRUE(holds(loaded, plugin));
    FreeLibrary(plugin);
    EXPECT_TRUE(loaded.read());
    EXPECT_FALSE(holds(loaded, plugin));
}

TEST(LoadedModules, FailsAtEachAllocation) {
    CountingAllocator allocator;
    std::size_t allowed = 0;
    for (;; ++allowed) {
        LoadedModules loaded;
        allocator.total_allocations = 0;
        allocator.allocation_limit = allowed;
        if (loaded.reserve(allocator.raw(), 1)) {
            break;
        }
        EXPECT_EQ(allocator.live_blocks, 0u);
    }
    EXPECT_EQ(allowed, 2u);
}
