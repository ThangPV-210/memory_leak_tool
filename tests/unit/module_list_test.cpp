#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>

#include "core/module_list.h"
#include "test_allocator.h"

using mlt::core::ModuleEntry;
using mlt::core::ModuleList;
using mlt::test::CountingAllocator;

namespace {

constexpr std::uintptr_t image_size = 0x1000;

std::uintptr_t base_of(std::size_t index) { return (index + 1) * image_size; }

// The entries live until the process ends, as in mlt.dll.
struct TestList {
    TestList() { modules.init(mlt::core::malloc_allocator()); }

    ModuleEntry* add(std::size_t index) {
        return modules.add(base_of(index), image_size, std::to_string(index),
                           {false, false, true, false, false});
    }

    ModuleList modules{};
};

}  // namespace

// The list replaced arrays of 1024 modules.
TEST(ModuleList, KeepsMoreThan1024Modules) {
    constexpr std::size_t module_count = 5000;
    TestList list;
    for (std::size_t index = 0; index < module_count; ++index) {
        ASSERT_NE(list.add(index), nullptr);
    }
    ASSERT_EQ(list.modules.size(), module_count);
    for (std::size_t index = 0; index < module_count; ++index) {
        const ModuleEntry& entry = list.modules.at(index);
        ASSERT_EQ(entry.base, base_of(index));
        ASSERT_EQ(entry.size, image_size);
        ASSERT_EQ(entry.path, std::to_string(index));
    }
}

TEST(ModuleList, CopiesThePath) {
    TestList list;
    std::string path = "plugin.dll";
    const ModuleEntry* const entry = list.modules.add(base_of(0), image_size, path);
    path.assign(path.size(), 'x');
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->path, "plugin.dll");
}

TEST(ModuleList, NewEntryHasNoFlagsByDefault) {
    TestList list;
    const ModuleEntry* const entry = list.modules.add(base_of(0), image_size, "plugin.dll");
    ASSERT_NE(entry, nullptr);
    EXPECT_FALSE(entry->is_exe);
    EXPECT_FALSE(entry->is_hooked);
    EXPECT_FALSE(entry->is_pending);
    EXPECT_FALSE(entry->has_static_crt);
    EXPECT_FALSE(entry->outlives_mlt);
    EXPECT_FALSE(entry->has_debug_heap);
    EXPECT_FALSE(entry->has_pdb);
}

TEST(ModuleList, EntriesStayWhereTheyAre) {
    TestList list;
    ModuleEntry* const first = list.add(0);
    for (std::size_t index = 1; index < 1000; ++index) {
        ASSERT_NE(list.add(index), nullptr);
    }
    EXPECT_EQ(&list.modules.at(0), first);
    EXPECT_TRUE(first->is_pending);
}

TEST(ModuleList, FailsWithoutMemory) {
    CountingAllocator allocator;
    ModuleList modules{};
    modules.init(allocator.raw());
    allocator.should_fail = true;
    EXPECT_EQ(modules.add(base_of(0), image_size, "plugin.dll"), nullptr);
    EXPECT_EQ(modules.size(), 0u);
    allocator.should_fail = false;
    EXPECT_NE(modules.add(base_of(0), image_size, "plugin.dll"), nullptr);
    EXPECT_EQ(modules.size(), 1u);
}

TEST(ModuleList, ReserveFailsAtEachAllocation) {
    constexpr std::size_t module_count = 1000;
    std::size_t allowed = 0;
    for (;; ++allowed) {
        CountingAllocator allocator;
        allocator.allocation_limit = allowed;
        ModuleList modules{};
        modules.init(allocator.raw());
        if (modules.reserve(module_count)) {
            break;
        }
        EXPECT_EQ(modules.size(), 0u);
        ASSERT_LT(allowed, module_count);
    }
    EXPECT_GT(allowed, 1u);
}

TEST(ModuleList, KeepsReservedModulesWithoutTheirPaths) {
    constexpr std::size_t module_count = 1000;
    CountingAllocator allocator;
    ModuleList modules{};
    modules.init(allocator.raw());
    ASSERT_TRUE(modules.reserve(module_count));
    allocator.should_fail = true;
    for (std::size_t index = 0; index < module_count; ++index) {
        const ModuleEntry* const entry = modules.add(base_of(index), image_size, "plugin.dll");
        ASSERT_NE(entry, nullptr);
        ASSERT_EQ(entry->base, base_of(index));
        ASSERT_EQ(entry->path, "<unknown module>");
    }
    EXPECT_EQ(modules.size(), module_count);
}

TEST(ModuleList, NewEntryTakesTheFlags) {
    TestList list;
    const ModuleEntry* const entry =
        list.modules.add(base_of(0), image_size, "plugin.dll", {false, true, true, true, true});
    ASSERT_NE(entry, nullptr);
    EXPECT_FALSE(entry->is_exe);
    EXPECT_TRUE(entry->is_hooked);
    EXPECT_TRUE(entry->is_pending);
    EXPECT_TRUE(entry->has_static_crt);
    EXPECT_TRUE(entry->outlives_mlt);
}

TEST(ModuleList, ReadersSeeWholeEntriesWhileAddRuns) {
    constexpr std::size_t module_count = 3000;
    TestList list;
    std::atomic<bool> all_whole{true};
    std::thread reader([&] {
        while (list.modules.size() < module_count) {
            const std::size_t count = list.modules.size();
            if (count != 0) {
                const ModuleEntry& last = list.modules.at(count - 1);
                all_whole = all_whole && last.is_pending && last.base == base_of(count - 1) &&
                            last.path == std::to_string(count - 1);
            }
        }
    });
    for (std::size_t index = 0; index < module_count; ++index) {
        EXPECT_NE(list.add(index), nullptr);
    }
    reader.join();
    EXPECT_TRUE(all_whole);
}
