#include "runtime/report_snapshot.h"

#include <gtest/gtest.h>

#include <cstdlib>
#include <string>

#include "test_allocator.h"

using mlt::runtime::max_snapshot_size;
using mlt::runtime::ReportSnapshot;

namespace {

constexpr std::size_t line_size = 1000;

std::string make_line(std::size_t size) { return std::string(size - 1, 'x') + '\n'; }

// The snapshot never frees its text, so the test does.
struct ReportSnapshotTest : testing::Test {
    ReportSnapshot snapshot{mlt::core::malloc_allocator()};
    ~ReportSnapshotTest() override { std::free(const_cast<char*>(snapshot.text().data())); }

    void fill_to_limit() {
        const std::string line = make_line(line_size);
        for (std::size_t index = 0; index < max_snapshot_size / line_size; ++index) {
            snapshot.append(line);
        }
    }
};

}  // namespace

TEST_F(ReportSnapshotTest, KeepsLinesInOrderWhileGrowing) {
    std::string expected;
    for (int index = 0; index < 5000; ++index) {
        const std::string line = "line " + std::to_string(index) + '\n';
        snapshot.append(line);
        expected += line;
    }
    EXPECT_EQ(snapshot.text(), expected);
    EXPECT_FALSE(snapshot.truncated());
}

TEST_F(ReportSnapshotTest, FillsUpToOneMebibyte) {
    fill_to_limit();
    snapshot.append(make_line(max_snapshot_size - snapshot.text().size()));
    EXPECT_EQ(snapshot.text().size(), std::size_t{1024 * 1024});
    EXPECT_FALSE(snapshot.truncated());
}

TEST(ReportSnapshot, WithoutALimitKeepsMoreThanOneMebibyte) {
    ReportSnapshot snapshot(mlt::core::malloc_allocator(), SIZE_MAX);
    const std::string line = make_line(line_size);
    for (std::size_t index = 0; index < 3 * max_snapshot_size / line_size; ++index) {
        snapshot.append(line);
    }
    EXPECT_FALSE(snapshot.truncated());
    EXPECT_EQ(snapshot.text().size(), 3 * max_snapshot_size / line_size * line_size);
    std::free(const_cast<char*>(snapshot.text().data()));
}

TEST(ReportSnapshot, SaysThatItRanOutOfMemory) {
    mlt::test::CountingAllocator allocator;
    allocator.should_fail = true;
    ReportSnapshot snapshot(allocator.raw(), SIZE_MAX);
    snapshot.append("line\n");
    EXPECT_TRUE(snapshot.truncated());
    EXPECT_TRUE(snapshot.text().empty());
}

TEST_F(ReportSnapshotTest, DropsTheWholeLinePastTheLimitAndEverythingAfter) {
    fill_to_limit();
    const std::string kept(snapshot.text());
    snapshot.append(make_line(line_size));
    EXPECT_TRUE(snapshot.truncated());
    snapshot.append("short\n");
    EXPECT_EQ(snapshot.text(), kept);
}

TEST_F(ReportSnapshotTest, StartsAgainAfterRelease) {
    fill_to_limit();
    snapshot.append(make_line(line_size));
    ASSERT_TRUE(snapshot.truncated());
    snapshot.release();
    EXPECT_TRUE(snapshot.text().empty());
    EXPECT_FALSE(snapshot.truncated());
    snapshot.append("again\n");
    EXPECT_EQ(snapshot.text(), "again\n");
}
