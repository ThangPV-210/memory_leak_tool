#include "core/freed_table.h"

#include <gtest/gtest.h>

#include <vector>

namespace {

using mlt::core::AllocRecord;
using mlt::core::freed_slot_count;
using mlt::core::FreedBlock;
using mlt::core::FreedTable;

const void* fake_ptr(std::uintptr_t address) { return reinterpret_cast<const void*>(address); }

class FreedTableTest : public ::testing::Test {
protected:
    std::vector<FreedBlock> slots_ = std::vector<FreedBlock>(freed_slot_count);
    FreedTable table_{slots_.data()};
};

}  // namespace

TEST_F(FreedTableTest, FindsRememberedBlock) {
    table_.remember(fake_ptr(0x1000), AllocRecord{32, 1, 7}, 9);
    FreedBlock found{};
    ASSERT_TRUE(table_.find(fake_ptr(0x1000), found));
    EXPECT_EQ(found.size, 32u);
    EXPECT_EQ(found.alloc_stack_id, 7u);
    EXPECT_EQ(found.free_stack_id, 9u);
}

TEST_F(FreedTableTest, MissesUnknownAndNullAddresses) {
    FreedBlock found{};
    EXPECT_FALSE(table_.find(fake_ptr(0x1000), found));
    EXPECT_FALSE(table_.find(nullptr, found));
}

TEST_F(FreedTableTest, NewerBlockEvictsOlderOneInTheSameSlot) {
    const void* const older = fake_ptr(0x1000);
    std::uintptr_t address = 0x1010;
    while (FreedTable::slot_of(fake_ptr(address)) != FreedTable::slot_of(older)) {
        address += 0x10;
    }
    table_.remember(older, AllocRecord{16, 1, 1}, 0);
    table_.remember(fake_ptr(address), AllocRecord{24, 2, 2}, 0);
    FreedBlock found{};
    EXPECT_FALSE(table_.find(older, found));
    ASSERT_TRUE(table_.find(fake_ptr(address), found));
    EXPECT_EQ(found.size, 24u);
}

TEST_F(FreedTableTest, ForgetsOnlyTheGivenBlock) {
    const void* const block = fake_ptr(0x1000);
    std::uintptr_t address = 0x1010;
    while (FreedTable::slot_of(fake_ptr(address)) != FreedTable::slot_of(block)) {
        address += 0x10;
    }
    table_.remember(block, AllocRecord{16, 1, 1}, 0);
    FreedBlock found{};
    table_.forget(fake_ptr(address));
    EXPECT_TRUE(table_.find(block, found));
    table_.forget(block);
    EXPECT_FALSE(table_.find(block, found));
}
