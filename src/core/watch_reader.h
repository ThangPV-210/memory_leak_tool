#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "core/watch_protocol.h"

namespace mlt::core {

struct WatchModule {
    std::uint64_t base;
    std::uint64_t size;
    std::wstring path;
};

struct WatchStack {
    std::uint32_t stack_id;
    std::vector<std::uint64_t> frames;
};

struct WatchScan {
    WatchScanHead head;
    std::vector<WatchModule> modules;
    std::vector<WatchStack> stacks;
    std::vector<WatchGroup> groups;
};

// Each reads the payload of one frame; false when its size or its counts are wrong.
bool read_hello(std::string_view payload, WatchHello& hello);
bool read_stats(std::string_view payload, WatchStats& stats);
bool read_scan(std::string_view payload, WatchScan& scan);

}  // namespace mlt::core
