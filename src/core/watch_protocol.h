#pragma once

#include <cstddef>
#include <cstdint>

namespace mlt::core {

// How mlt.dll reports to mlt_watch over a byte pipe that mlt_watch creates. Both run on one PC, so
// every number has the byte order and layout of the x64 structs below.

// Holds the name of the pipe without its \\.\pipe\ prefix; mlt.dll sends nothing without it.
constexpr wchar_t watch_pipe_variable[] = L"MLT_WATCH_PIPE";
constexpr wchar_t watch_interval_variable[] = L"MLT_WATCH_INTERVAL_MS";
constexpr wchar_t watch_pipe_prefix[] = L"\\\\.\\pipe\\";

// Raise it with every change to a frame.
constexpr std::uint32_t watch_protocol_version = 2;
constexpr std::uint32_t max_watch_payload_size = 256 * 1024 * 1024;

enum class WatchFrameKind : std::uint32_t { hello = 1, stats, scan, exiting };

// Starts every frame; payload_size bytes follow it.
struct WatchFrameHeader {
    std::uint32_t payload_size;
    WatchFrameKind kind;
};

// Always the first frame. The version stays its first member in every version.
struct WatchHello {
    std::uint32_t protocol_version;
    std::uint32_t process_id;
};

// The registry has 256 shards; bit N of word N / 64 stands for shard N.
constexpr std::size_t watch_shard_count = 256;
struct WatchShardMask {
    std::uint64_t words[watch_shard_count / 64];
};

struct WatchStats {
    std::uint64_t uptime_ms;
    std::uint64_t total_allocs;
    std::uint64_t total_frees;
    std::uint64_t live_blocks;
    std::uint64_t live_bytes;
    std::uint64_t peak_bytes;
    WatchShardMask skipped_shards;
};

// Then come the modules, the stacks and the groups. A stack is sent only once, in the first scan
// that finds a block from it.
struct WatchScanHead {
    std::uint64_t uptime_ms;
    // Blocks in these shards are missing. All bits are set when any block may be missing.
    WatchShardMask skipped_shards;
    std::uint32_t module_count;
    std::uint32_t stack_count;
    std::uint32_t group_count;
    std::uint32_t reserved;
};

// Then path_length UTF-16 units without a terminating null.
struct WatchModuleHead {
    std::uint64_t base;
    std::uint64_t size;
    std::uint32_t path_length;
    std::uint32_t reserved;
};

// The upper bits of a return address are set when mlt.dll no longer knows its module.
constexpr std::uint64_t watch_address_mask = 0xffff'ffff'ffff;

// Then depth return addresses of 64 bits, innermost first.
struct WatchStackHead {
    std::uint32_t stack_id;
    std::uint32_t depth;
};

// The live blocks of one stack. Stack id 0 collects the blocks without a stack.
struct WatchGroup {
    std::uint64_t blocks;
    std::uint64_t bytes;
    std::uint32_t stack_id;
    std::uint32_t reserved;
};

}  // namespace mlt::core
