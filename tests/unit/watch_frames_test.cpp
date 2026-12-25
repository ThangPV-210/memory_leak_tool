#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <string_view>

#include "core/watch_reader.h"
#include "core/watch_writer.h"
#include "test_allocator.h"

using mlt::core::read_hello;
using mlt::core::read_scan;
using mlt::core::read_stats;
using mlt::core::WatchFrameHeader;
using mlt::core::WatchFrameKind;
using mlt::core::WatchGroup;
using mlt::core::WatchHello;
using mlt::core::WatchModuleHead;
using mlt::core::WatchScan;
using mlt::core::WatchScanHead;
using mlt::core::WatchStackHead;
using mlt::core::WatchStats;
using mlt::core::WatchWriter;
using mlt::test::CountingAllocator;

namespace {

constexpr std::wstring_view module_path = L"C:\\app\\tệp.exe";

std::string_view payload_of(const WatchWriter& writer) {
    return {reinterpret_cast<const char*>(writer.data()) + sizeof(WatchFrameHeader),
            writer.size() - sizeof(WatchFrameHeader)};
}

void put_test_scan(WatchWriter& writer) {
    WatchScanHead head{};
    head.uptime_ms = 1234;
    head.skipped_shards.words[3] = 5;
    writer.begin(WatchFrameKind::scan);
    writer.put(head);
    writer.put(WatchModuleHead{0x10000, 0x2000, static_cast<std::uint32_t>(module_path.size()), 0});
    writer.put(module_path.data(), module_path.size() * sizeof(wchar_t));
    writer.put(WatchStackHead{7, 2});
    const std::uint64_t frames[] = {0x10010, 0x10020};
    writer.put(frames, sizeof(frames));
    writer.put(WatchStackHead{0, 0});
    writer.put(WatchGroup{3, 96, 7, 0});
    writer.put(WatchGroup{1, 8, 0, 0});
    head.module_count = 1;
    head.stack_count = 2;
    head.group_count = 2;
    writer.replace(0, head);
}

}  // namespace

TEST(WatchFrames, ScanKeepsEveryPart) {
    WatchWriter writer(mlt::core::malloc_allocator());
    put_test_scan(writer);
    ASSERT_TRUE(writer.finish());
    WatchFrameHeader header{};
    std::memcpy(&header, writer.data(), sizeof(header));
    EXPECT_EQ(header.kind, WatchFrameKind::scan);
    EXPECT_EQ(header.payload_size, writer.size() - sizeof(header));

    WatchScan scan;
    ASSERT_TRUE(read_scan(payload_of(writer), scan));
    EXPECT_EQ(scan.head.uptime_ms, 1234u);
    EXPECT_EQ(scan.head.skipped_shards.words[3], 5u);
    ASSERT_EQ(scan.modules.size(), 1u);
    EXPECT_EQ(scan.modules[0].base, 0x10000u);
    EXPECT_EQ(scan.modules[0].size, 0x2000u);
    EXPECT_EQ(scan.modules[0].path, module_path);
    ASSERT_EQ(scan.stacks.size(), 2u);
    EXPECT_EQ(scan.stacks[0].stack_id, 7u);
    EXPECT_EQ(scan.stacks[0].frames, (std::vector<std::uint64_t>{0x10010, 0x10020}));
    EXPECT_TRUE(scan.stacks[1].frames.empty());
    ASSERT_EQ(scan.groups.size(), 2u);
    EXPECT_EQ(scan.groups[0].stack_id, 7u);
    EXPECT_EQ(scan.groups[0].blocks, 3u);
    EXPECT_EQ(scan.groups[0].bytes, 96u);
}

TEST(WatchFrames, RejectsEveryCutOrLongerScan) {
    WatchWriter writer(mlt::core::malloc_allocator());
    put_test_scan(writer);
    ASSERT_TRUE(writer.finish());
    const std::string_view payload = payload_of(writer);
    WatchScan scan;
    for (std::size_t length = 0; length < payload.size(); ++length) {
        EXPECT_FALSE(read_scan(payload.substr(0, length), scan)) << length;
    }
    EXPECT_FALSE(read_scan(std::string(payload) + '\0', scan));
}

TEST(WatchFrames, RejectsCountsThePayloadCannotHold) {
    WatchWriter writer(mlt::core::malloc_allocator());
    WatchScanHead head{};
    head.group_count = UINT32_MAX;
    writer.begin(WatchFrameKind::scan);
    writer.put(head);
    ASSERT_TRUE(writer.finish());
    WatchScan scan;
    EXPECT_FALSE(read_scan(payload_of(writer), scan));

    head.group_count = 0;
    head.module_count = 1;
    writer.begin(WatchFrameKind::scan);
    writer.put(head);
    writer.put(WatchModuleHead{0, 0, UINT32_MAX, 0});
    ASSERT_TRUE(writer.finish());
    EXPECT_FALSE(read_scan(payload_of(writer), scan));

    head.module_count = 0;
    head.stack_count = 1;
    writer.begin(WatchFrameKind::scan);
    writer.put(head);
    writer.put(WatchStackHead{1, 65});
    const std::uint64_t frames[65] = {};
    writer.put(frames, sizeof(frames));
    ASSERT_TRUE(writer.finish());
    EXPECT_FALSE(read_scan(payload_of(writer), scan));
}

TEST(WatchFrames, HelloOfALaterVersionStillShowsItsVersion) {
    WatchWriter writer(mlt::core::malloc_allocator());
    writer.begin(WatchFrameKind::hello);
    writer.put(WatchHello{99, 42});
    writer.put(std::uint64_t{1});
    ASSERT_TRUE(writer.finish());
    WatchHello hello{};
    ASSERT_TRUE(read_hello(payload_of(writer), hello));
    EXPECT_EQ(hello.protocol_version, 99u);
    WatchStats stats{};
    EXPECT_FALSE(read_stats(payload_of(writer), stats));
}

TEST(WatchFrames, WriterFailsWithoutMemoryAndRecovers) {
    CountingAllocator allocator;
    {
        WatchWriter writer(allocator.raw());
        allocator.should_fail = true;
        writer.begin(WatchFrameKind::hello);
        writer.put(WatchHello{1, 2});
        writer.replace(0, WatchHello{1, 3});
        EXPECT_FALSE(writer.finish());
        allocator.should_fail = false;
        writer.begin(WatchFrameKind::hello);
        writer.put(WatchHello{1, 2});
        EXPECT_TRUE(writer.finish());
        EXPECT_EQ(writer.size(), sizeof(WatchFrameHeader) + sizeof(WatchHello));
    }
    EXPECT_EQ(allocator.live_blocks, 0u);
}
