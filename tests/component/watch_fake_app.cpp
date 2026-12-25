#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>

#include "core/watch_protocol.h"

// Usage: MODE EXIT_CODE. Sends what mlt.dll would send to mlt_watch, then something wrong.
namespace {

using mlt::core::WatchFrameHeader;
using mlt::core::WatchFrameKind;

constexpr int scan_count = 12;
constexpr int short_scan_count = 28;
constexpr std::uint64_t live_blocks = 5;
// Longer than mlt_watch waits for a program whose pipe has ended.
constexpr DWORD outlive_ms = 3000;
constexpr DWORD largest_handle = 0x1000;

template <class Value>
std::string bytes_of(const Value& value) {
    return {reinterpret_cast<const char*>(&value), sizeof(value)};
}

class Sender {
public:
    Sender() {
        wchar_t name[128];
        GetEnvironmentVariableW(mlt::core::watch_pipe_variable, name, 128);
        pipe_ = CreateFileW((mlt::core::watch_pipe_prefix + std::wstring(name)).c_str(),
                            GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    void send(WatchFrameKind kind, const std::string& payload) {
        send_bytes(bytes_of(WatchFrameHeader{static_cast<std::uint32_t>(payload.size()), kind}) +
                   payload);
    }
    void send_bytes(const std::string& bytes) {
        DWORD written = 0;
        WriteFile(pipe_, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    }
    void close() { CloseHandle(pipe_); }

private:
    HANDLE pipe_;
};

std::string stats_payload() {
    mlt::core::WatchStats stats{};
    stats.live_blocks = live_blocks;
    return bytes_of(stats);
}

std::string scan_payload(std::uint64_t uptime_ms, std::uint64_t blocks = live_blocks,
                         const mlt::core::WatchShardMask& skipped_shards = {}) {
    mlt::core::WatchScanHead head{};
    head.uptime_ms = uptime_ms;
    head.skipped_shards = skipped_shards;
    head.group_count = 1;
    return bytes_of(head) + bytes_of(mlt::core::WatchGroup{blocks, blocks * 16, 0, 0});
}

// The stack grows by 100 blocks in each of these scans.
void send_short_scans(Sender& sender, int count, bool may_lack_any_block) {
    for (int index = 0; index < count; ++index) {
        mlt::core::WatchShardMask skipped_shards{};
        if (may_lack_any_block) {
            std::fill(std::begin(skipped_shards.words), std::end(skipped_shards.words), ~0ull);
        } else {
            skipped_shards.words[0] = 1ull << index;
        }
        const int scan = scan_count + 1 + index;
        sender.send(WatchFrameKind::scan,
                    scan_payload(static_cast<std::uint64_t>(scan),
                                 static_cast<std::uint64_t>(scan) * 100, skipped_shards));
    }
    sender.send(WatchFrameKind::exiting, "");
}

// Prints the path of every file this process has open.
void list_files() {
    int file_count = 0;
    for (DWORD_PTR value = 4; value < largest_handle; value += 4) {
        const HANDLE handle = reinterpret_cast<HANDLE>(value);
        wchar_t path[1024];
        if (GetFileType(handle) == FILE_TYPE_DISK &&
            GetFinalPathNameByHandleW(handle, path, 1024, 0) != 0) {
            std::fprintf(stderr, "%ls\n", path);
            ++file_count;
        }
    }
    std::fprintf(stderr, "FAKE APP: %d files open\n", file_count);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        return 1;
    }
    const std::string mode = argv[1];
    Sender sender;
    const std::uint32_t version =
        mlt::core::watch_protocol_version + (mode == "other_version" ? 1 : 0);
    sender.send(WatchFrameKind::hello,
                bytes_of(mlt::core::WatchHello{version, GetCurrentProcessId()}));
    for (int scan = 1; scan <= scan_count; ++scan) {
        sender.send(WatchFrameKind::stats, stats_payload());
        const auto uptime_ms = static_cast<std::uint64_t>(scan);
        sender.send(WatchFrameKind::scan,
                    scan_payload(uptime_ms, mode == "growth_then_any_block_lost" ? uptime_ms * 100
                                                                                 : live_blocks));
    }
    if (mode == "unknown_frame") {
        sender.send(static_cast<WatchFrameKind>(99), "");
    } else if (mode == "huge_frame") {
        sender.send_bytes(bytes_of(WatchFrameHeader{0xffffffff, WatchFrameKind::scan}));
    } else if (mode == "short_stats") {
        sender.send(WatchFrameKind::stats, stats_payload().substr(8));
    } else if (mode == "cut_scan") {
        sender.send(WatchFrameKind::scan, scan_payload(1).substr(0, 70));
    } else if (mode == "closed_pipe") {
        sender.close();
        Sleep(outlive_ms);
    } else if (mode == "any_block_lost" || mode == "growth_then_any_block_lost") {
        send_short_scans(sender, short_scan_count, true);
    } else if (mode == "other_shards_lost") {
        send_short_scans(sender, short_scan_count, false);
    } else if (mode == "one_short_scan") {
        send_short_scans(sender, 1, false);
    } else if (mode == "list_files") {
        list_files();
        sender.send(WatchFrameKind::exiting, "");
    }
    return std::atoi(argv[2]);
}
