#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>

#include "core/module_list.h"
#include "test_allocator.h"

using mlt::core::address_of;
using mlt::core::ModuleEntry;
using mlt::core::ModuleIdentity;
using mlt::core::ModuleList;
using mlt::test::CountingAllocator;

namespace {

constexpr std::size_t image_size = 0x1000;

ModuleIdentity identity_at(std::uintptr_t base) { return {base, image_size, 7, {1, 2, 3}}; }

std::uintptr_t base_of(std::size_t index) { return (index + 1) * image_size; }

// The entries live until the process ends, as in mlt.dll.
struct TestList {
    TestList() { modules.init(mlt::core::malloc_allocator()); }

    ModuleList modules{};
};

}  // namespace

// The list replaced arrays of 1024 modules.
TEST(ModuleList, KeepsMoreThan1024Modules) {
    constexpr std::size_t module_count = 5000;
    TestList list;
    for (std::size_t index = 0; index < module_count; ++index) {
        ASSERT_NE(list.modules.add(identity_at(base_of(index)), std::to_string(index)), nullptr);
    }
    ASSERT_EQ(list.modules.size(), module_count);
    for (std::size_t index = 0; index < module_count; ++index) {
        ASSERT_EQ(list.modules.at(index).path, std::to_string(index));
        ASSERT_EQ(list.modules.find_loaded(base_of(index)), &list.modules.at(index));
    }
}

TEST(ModuleList, CopiesThePath) {
    TestList list;
    std::string path = "plugin.dll";
    const ModuleEntry* const entry = list.modules.add(identity_at(base_of(0)), path);
    path.assign(path.size(), 'x');
    ASSERT_NE(entry, nullptr);
    EXPECT_EQ(entry->path, "plugin.dll");
}

TEST(ModuleList, FindsOnlyTheRangeOfALoadedModule) {
    TestList list;
    const std::uintptr_t base = base_of(3);
    ModuleEntry* const entry = list.modules.add(identity_at(base), "plugin.dll");
    EXPECT_EQ(list.modules.find_loaded(base - 1), nullptr);
    EXPECT_EQ(list.modules.find_loaded(base), entry);
    EXPECT_EQ(list.modules.find_loaded(base + image_size - 1), entry);
    EXPECT_EQ(list.modules.find_loaded(base + image_size), nullptr);
    list.modules.mark_unloaded(base);
    EXPECT_EQ(list.modules.find_loaded(base), nullptr);
    EXPECT_EQ(list.modules.at(0).path, "plugin.dll");
}

TEST(ModuleList, ReusesTheEntryOfTheSameDll) {
    TestList list;
    ModuleEntry* const entry = list.modules.add(identity_at(base_of(0)), "plugin.dll");
    entry->is_pending = true;
    for (int round = 0; round < 100; ++round) {
        list.modules.mark_unloaded(base_of(0));
        EXPECT_FALSE(entry->is_loaded);
        EXPECT_FALSE(entry->is_pending);
        EXPECT_EQ(list.modules.add(identity_at(base_of(0)), "plugin.dll"), entry);
        EXPECT_TRUE(entry->is_loaded);
    }
    EXPECT_EQ(list.modules.size(), 1u);
}

TEST(ModuleList, KeepsOtherBuildsApart) {
    TestList list;
    const ModuleIdentity identity = identity_at(base_of(0));
    ModuleIdentity other_base = identity;
    other_base.base = base_of(1);
    ModuleIdentity other_size = identity;
    other_size.size = 2 * image_size;
    ModuleIdentity other_time = identity;
    other_time.time_stamp = 8;
    // A reproducible build may keep the time stamp.
    ModuleIdentity other_guid = identity;
    other_guid.pdb_guid[15] = 9;
    list.modules.add(identity, "plugin.dll");
    std::size_t expected_count = 1;
    for (const ModuleIdentity& other : {other_base, other_size, other_time, other_guid}) {
        list.modules.mark_unloaded(base_of(0));
        list.modules.add(other, "plugin.dll");
        EXPECT_EQ(list.modules.size(), ++expected_count);
    }
    list.modules.add(identity, "other.dll");
    EXPECT_EQ(list.modules.size(), ++expected_count);
}

TEST(ModuleList, TellsModulesAtSharedAddressesApart) {
    TestList list;
    const ModuleIdentity first = identity_at(base_of(4));
    ModuleIdentity second = identity_at(base_of(3));
    second.size = 2 * image_size;
    const auto* const frame = reinterpret_cast<const void*>(base_of(4) + 16);
    const ModuleEntry* const first_entry = list.modules.add(first, "first.dll");
    list.modules.add(identity_at(base_of(5)), "neighbour.dll");
    EXPECT_FALSE(list.modules.has_replaced_modules());
    EXPECT_EQ(list.modules.tag_frame(frame), frame);
    EXPECT_EQ(list.modules.swap_count(), 0u);

    list.modules.mark_unloaded(first.base);
    const ModuleEntry* const second_entry = list.modules.add(second, "second.dll");
    EXPECT_TRUE(list.modules.has_replaced_modules());
    EXPECT_EQ(list.modules.swap_count(), 1u);
    const void* const second_frame = list.modules.tag_frame(frame);
    EXPECT_NE(second_frame, frame);
    EXPECT_EQ(address_of(second_frame), address_of(frame));
    EXPECT_EQ(list.modules.find_module(second_frame), second_entry);
    // Tagged while the first module was loaded, so not at all.
    EXPECT_EQ(list.modules.find_module(frame), first_entry);

    list.modules.mark_unloaded(second.base);
    list.modules.add(first, "first.dll");
    EXPECT_EQ(list.modules.swap_count(), 2u);
    EXPECT_EQ(list.modules.tag_frame(frame), frame);
    EXPECT_EQ(list.modules.find_module(second_frame), second_entry);
    EXPECT_EQ(list.modules.size(), 3u);
}

TEST(ModuleList, FailsWithoutMemory) {
    CountingAllocator allocator;
    ModuleList modules{};
    modules.init(allocator.raw());
    allocator.should_fail = true;
    EXPECT_EQ(modules.add(identity_at(base_of(0)), "plugin.dll"), nullptr);
    EXPECT_EQ(modules.size(), 0u);
    allocator.should_fail = false;
    EXPECT_NE(modules.add(identity_at(base_of(0)), "plugin.dll"), nullptr);
    EXPECT_EQ(modules.size(), 1u);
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
                all_whole = all_whole && last.identity.base == base_of(count - 1) &&
                            last.path == std::to_string(count - 1);
            }
        }
    });
    for (std::size_t index = 0; index < module_count; ++index) {
        list.modules.add(identity_at(base_of(index)), std::to_string(index));
    }
    reader.join();
    EXPECT_TRUE(all_whole);
}
