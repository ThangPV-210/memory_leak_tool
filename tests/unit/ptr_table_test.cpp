#include <gtest/gtest.h>

#include <random>
#include <unordered_map>

#include "core/ptr_table.h"
#include "test_allocator.h"

using mlt::core::AllocRecord;
using mlt::core::PtrTable;
using mlt::test::CountingAllocator;
using mlt::test::fake_ptr;

namespace {

AllocRecord make_record(std::size_t size) { return {size, 0, 1}; }

}  // namespace

TEST(PtrTable, InsertThenFind) {
    PtrTable table;
    ASSERT_TRUE(table.insert(fake_ptr(1), {32, 7, 3}));
    const AllocRecord* found = table.find(fake_ptr(1));
    ASSERT_NE(found, nullptr);
    EXPECT_EQ(found->size, 32u);
    EXPECT_EQ(found->seq, 7u);
    EXPECT_EQ(found->stack_id, 3u);
    EXPECT_EQ(table.size(), 1u);
}

TEST(PtrTable, FindMissingReturnsNull) {
    PtrTable table;
    EXPECT_EQ(table.find(fake_ptr(1)), nullptr);
    ASSERT_TRUE(table.insert(fake_ptr(1), make_record(8)));
    EXPECT_EQ(table.find(fake_ptr(2)), nullptr);
}

TEST(PtrTable, RejectsNullPointer) {
    PtrTable table;
    EXPECT_FALSE(table.insert(nullptr, make_record(8)));
    EXPECT_EQ(table.find(nullptr), nullptr);
    EXPECT_FALSE(table.erase(nullptr));
    EXPECT_EQ(table.size(), 0u);
}

TEST(PtrTable, InsertExistingOverwrites) {
    PtrTable table;
    ASSERT_TRUE(table.insert(fake_ptr(1), make_record(8)));
    ASSERT_TRUE(table.insert(fake_ptr(1), make_record(64)));
    EXPECT_EQ(table.size(), 1u);
    EXPECT_EQ(table.find(fake_ptr(1))->size, 64u);
}

TEST(PtrTable, EraseReturnsRemovedRecord) {
    PtrTable table;
    ASSERT_TRUE(table.insert(fake_ptr(1), {48, 5, 2}));
    AllocRecord removed{};
    ASSERT_TRUE(table.erase(fake_ptr(1), &removed));
    EXPECT_EQ(removed.size, 48u);
    EXPECT_EQ(removed.seq, 5u);
    EXPECT_EQ(removed.stack_id, 2u);
    EXPECT_EQ(table.find(fake_ptr(1)), nullptr);
    EXPECT_EQ(table.size(), 0u);
}

TEST(PtrTable, EraseTwiceFailsSecondTime) {
    PtrTable table;
    ASSERT_TRUE(table.insert(fake_ptr(1), make_record(8)));
    EXPECT_TRUE(table.erase(fake_ptr(1)));
    EXPECT_FALSE(table.erase(fake_ptr(1)));
    EXPECT_EQ(table.size(), 0u);
}

TEST(PtrTable, GrowKeepsAllEntries) {
    constexpr std::size_t entry_count = 20000;
    PtrTable table;
    for (std::size_t index = 0; index < entry_count; ++index) {
        ASSERT_TRUE(table.insert(fake_ptr(index), make_record(index)));
    }
    EXPECT_EQ(table.size(), entry_count);
    EXPECT_GT(table.capacity(), entry_count);
    for (std::size_t index = 0; index < entry_count; ++index) {
        const AllocRecord* found = table.find(fake_ptr(index));
        ASSERT_NE(found, nullptr);
        EXPECT_EQ(found->size, index);
    }
}

TEST(PtrTable, ForEachVisitsEveryEntryOnce) {
    constexpr std::size_t entry_count = 1000;
    PtrTable table;
    for (std::size_t index = 0; index < entry_count; ++index) {
        ASSERT_TRUE(table.insert(fake_ptr(index), make_record(index)));
    }
    std::unordered_map<const void*, std::size_t> visit_counts;
    table.for_each([&](const void* ptr, const AllocRecord& record) {
        ++visit_counts[ptr];
        EXPECT_EQ(ptr, fake_ptr(record.size));
    });
    EXPECT_EQ(visit_counts.size(), entry_count);
    for (const auto& [ptr, visits] : visit_counts) {
        EXPECT_EQ(visits, 1u);
    }
}

TEST(PtrTable, RandomOperationsMatchReference) {
    constexpr int operation_count = 200000;
    PtrTable table;
    std::unordered_map<const void*, std::size_t> reference;
    std::mt19937 generator(20261122);
    std::uniform_int_distribution<std::size_t> pick_key(0, 4999);
    std::uniform_int_distribution<int> pick_operation(0, 2);
    for (int step = 0; step < operation_count; ++step) {
        const void* ptr = fake_ptr(pick_key(generator));
        switch (pick_operation(generator)) {
            case 0: {
                const auto size = static_cast<std::size_t>(step);
                ASSERT_TRUE(table.insert(ptr, make_record(size)));
                reference[ptr] = size;
                break;
            }
            case 1: {
                const bool expected = reference.erase(ptr) == 1;
                ASSERT_EQ(table.erase(ptr), expected);
                break;
            }
            default: {
                const AllocRecord* found = table.find(ptr);
                const auto expected = reference.find(ptr);
                ASSERT_EQ(found != nullptr, expected != reference.end());
                if (found != nullptr) {
                    ASSERT_EQ(found->size, expected->second);
                }
                break;
            }
        }
        ASSERT_EQ(table.size(), reference.size());
    }
    std::size_t visited = 0;
    table.for_each([&](const void* ptr, const AllocRecord& record) {
        ++visited;
        const auto expected = reference.find(ptr);
        ASSERT_NE(expected, reference.end());
        EXPECT_EQ(record.size, expected->second);
    });
    EXPECT_EQ(visited, reference.size());
}

TEST(PtrTable, UsesAllocatorAndFreesEverything) {
    CountingAllocator allocator;
    {
        PtrTable table(allocator.raw());
        EXPECT_EQ(allocator.total_allocations, 0u);
        for (std::size_t index = 0; index < 5000; ++index) {
            ASSERT_TRUE(table.insert(fake_ptr(index), make_record(index)));
        }
        EXPECT_GT(allocator.total_allocations, 1u);
        EXPECT_EQ(allocator.live_blocks, 1u);
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}

TEST(PtrTable, AllocationFailureKeepsTableUsable) {
    CountingAllocator allocator;
    PtrTable table(allocator.raw());
    allocator.should_fail = true;
    EXPECT_FALSE(table.insert(fake_ptr(0), make_record(0)));
    EXPECT_EQ(table.size(), 0u);
    EXPECT_EQ(table.find(fake_ptr(0)), nullptr);

    allocator.should_fail = false;
    std::size_t inserted = 0;
    // Fill up to the load factor limit of the first table.
    while ((inserted + 1) * 10 <= 128 * 7) {
        ASSERT_TRUE(table.insert(fake_ptr(inserted), make_record(inserted)));
        ++inserted;
    }
    ASSERT_EQ(table.capacity(), 128u);

    allocator.should_fail = true;
    EXPECT_FALSE(table.insert(fake_ptr(inserted), make_record(inserted)));
    EXPECT_EQ(table.size(), inserted);
    EXPECT_EQ(table.capacity(), 128u);
    for (std::size_t index = 0; index < inserted; ++index) {
        ASSERT_NE(table.find(fake_ptr(index)), nullptr);
    }

    allocator.should_fail = false;
    EXPECT_TRUE(table.insert(fake_ptr(inserted), make_record(inserted)));
    EXPECT_EQ(table.size(), inserted + 1);
}

TEST(PtrTable, InsertReportsReplacedRecord) {
    PtrTable table;
    bool was_replaced = true;
    AllocRecord replaced{};
    EXPECT_TRUE(table.insert(fake_ptr(1), make_record(1), was_replaced, replaced));
    EXPECT_FALSE(was_replaced);
    EXPECT_TRUE(table.insert(fake_ptr(1), make_record(2), was_replaced, replaced));
    EXPECT_TRUE(was_replaced);
    EXPECT_EQ(replaced.size, make_record(1).size);
    EXPECT_EQ(replaced.seq, make_record(1).seq);
    EXPECT_EQ(table.size(), 1u);
}

TEST(PtrTable, EraseIfRemovesExactlyTheMatches) {
    // Every load of the smallest table, so chains wrap around its end too.
    for (std::size_t entry_count = 1; entry_count <= 89; ++entry_count) {
        SCOPED_TRACE(entry_count);
        PtrTable table;
        for (std::size_t index = 0; index < entry_count; ++index) {
            AllocRecord record = make_record(index);
            record.heap_id = static_cast<std::uint16_t>(index % 3);
            ASSERT_TRUE(table.insert(fake_ptr(index), record));
        }
        std::size_t erased_count = 0;
        table.erase_if([](const AllocRecord& record) { return record.heap_id == 1; },
                       [&](const AllocRecord& record) {
                           EXPECT_EQ(record.heap_id, 1u);
                           ++erased_count;
                       });
        EXPECT_EQ(erased_count, (entry_count + 1) / 3);
        EXPECT_EQ(table.size(), entry_count - erased_count);
        for (std::size_t index = 0; index < entry_count; ++index) {
            EXPECT_EQ(table.find(fake_ptr(index)) != nullptr, index % 3 != 1) << index;
        }
    }
}

TEST(PtrTable, EraseIfOnEmptyTable) {
    PtrTable table;
    table.erase_if([](const AllocRecord&) { return true; },
                   [](const AllocRecord&) { ADD_FAILURE() << "nothing to erase"; });
    EXPECT_EQ(table.size(), 0u);
}
