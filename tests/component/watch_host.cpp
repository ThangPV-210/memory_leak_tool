#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <bitset>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "core/watch_reader.h"
#include "watched_program.h"

// Usage: MODE PROGRAM [ARGUMENTS]. Stands in for mlt_watch and checks what mlt.dll sends.
// The mode can also be a number: that many runs of watch_exit must all print their whole report.
namespace {

using mlt::core::WatchFrameKind;
using mlt::core::WatchScan;
using mlt::core::WatchStats;
using mlt::watch::Frame;
using mlt::watch::ReadStatus;
using mlt::watch::WatchedProgram;

constexpr std::uint64_t scan_interval_ms = 100;
// Fills the pipe in less than a second.
constexpr std::uint64_t shortest_interval_ms = 1;
constexpr std::size_t least_full_pipe_size = 60 * 1024;
constexpr DWORD longest_wait_ms = 30'000;
constexpr std::string_view exit_report_header = "==== mlt: 2 leak groups, 200,001 blocks, ";
// Then the report is only the snapshot from before DLL destructors ran.
constexpr std::string_view killed_thread_notice = "a thread did not release an mlt lock in time";

int failure_count = 0;

void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "HOST FAIL: %s\n", what);
        ++failure_count;
    }
}

struct Recording {
    std::size_t byte_count = 0;
    std::vector<WatchFrameKind> kinds;
    std::vector<WatchScan> scans;
    std::vector<WatchStats> stats;
};

// Reads until the program ends or has sent this many scans.
Recording record(WatchedProgram& program, std::size_t scan_limit = SIZE_MAX) {
    Recording recording;
    Frame frame;
    ReadStatus status = ReadStatus::frame;
    while (recording.scans.size() < scan_limit &&
           (status = program.read_frame(frame, longest_wait_ms)) == ReadStatus::frame) {
        recording.kinds.push_back(frame.kind);
        recording.byte_count += frame.payload.size();
        if (frame.kind == WatchFrameKind::hello) {
            mlt::core::WatchHello hello{};
            check(mlt::core::read_hello(frame.payload, hello) &&
                      hello.protocol_version == mlt::core::watch_protocol_version &&
                      hello.process_id == GetProcessId(program.process()),
                  "hello names the version and the process");
        } else if (frame.kind == WatchFrameKind::scan) {
            check(mlt::core::read_scan(frame.payload, recording.scans.emplace_back()),
                  "a whole scan");
        } else if (frame.kind == WatchFrameKind::stats) {
            check(mlt::core::read_stats(frame.payload, recording.stats.emplace_back()),
                  "whole stats");
        }
    }
    check(status != ReadStatus::timed_out, "frames keep coming");
    check(!recording.kinds.empty() && recording.kinds.front() == WatchFrameKind::hello,
          "hello comes first");
    return recording;
}

std::size_t skipped_count(const mlt::core::WatchShardMask& mask) {
    std::size_t count = 0;
    for (const std::uint64_t word : mask.words) {
        count += std::bitset<64>(word).count();
    }
    return count;
}

bool holds_address(const mlt::core::WatchModule& module, std::uint64_t address) {
    return address - module.base < module.size;
}

void check_growing_scans(const Recording& recording, const std::wstring& program_path) {
    check(!recording.kinds.empty() && recording.kinds.back() == WatchFrameKind::exiting,
          "the exit is the last frame");
    check(recording.scans.size() >= 5, "a scan about every 100 ms");
    check(recording.stats.size() >= 5, "stats as often as short scans");
    std::map<std::uint32_t, std::uint64_t> last_blocks;
    std::map<std::uint32_t, int> growth_counts;
    std::map<std::uint32_t, std::vector<std::uint64_t>> stacks;
    for (const WatchScan& scan : recording.scans) {
        check(skipped_count(scan.head.skipped_shards) == 0, "a complete scan");
        for (const mlt::core::WatchStack& stack : scan.stacks) {
            check(stacks.emplace(stack.stack_id, stack.frames).second, "each stack comes once");
        }
        for (const mlt::core::WatchGroup& group : scan.groups) {
            check(stacks.count(group.stack_id) == 1, "the stack of each group is known");
            check(group.blocks != 0, "only groups with blocks");
            growth_counts[group.stack_id] += group.blocks > last_blocks[group.stack_id] ? 1 : 0;
            last_blocks[group.stack_id] = group.blocks;
        }
        check(scan.modules.front().path == program_path, "the exe is the first module");
    }
    if (recording.scans.empty()) {
        return;
    }
    // The leak grows in every scan, and its innermost frame lies in the exe.
    std::uint32_t growing_id = 0;
    for (const auto& [stack_id, growth_count] : growth_counts) {
        if (static_cast<std::size_t>(growth_count) == recording.scans.size()) {
            growing_id = stack_id;
        }
    }
    const std::vector<std::uint64_t>& frames = stacks[growing_id];
    check(!frames.empty() && holds_address(recording.scans.back().modules.front(), frames.front()),
          "the leaking stack starts in the exe");
    const WatchStats& last_stats = recording.stats.back();
    check(last_stats.live_blocks >= last_blocks[growing_id] / 2 &&
              last_stats.live_bytes >= last_stats.live_blocks,
          "stats count the leak");
}

void check_locked_shard(const Recording& recording) {
    std::map<std::size_t, int> scans_by_count;
    std::set<std::vector<std::uint64_t>> masks;
    for (const WatchScan& scan : recording.scans) {
        const std::size_t count = skipped_count(scan.head.skipped_shards);
        ++scans_by_count[count];
        if (count == 1) {
            masks.insert({std::begin(scan.head.skipped_shards.words),
                          std::end(scan.head.skipped_shards.words)});
        }
    }
    check(scans_by_count[1] >= 3, "scans say that one shard is missing");
    check(masks.size() == 1, "it is always the same shard");
    check(std::any_of(
              recording.stats.begin(), recording.stats.end(),
              [](const WatchStats& stats) { return skipped_count(stats.skipped_shards) == 1; }),
          "stats say it too");
}

std::string read_all(HANDLE pipe) {
    std::string text;
    char buffer[4096];
    DWORD received = 0;
    while (ReadFile(pipe, buffer, sizeof(buffer), &received, nullptr) && received != 0) {
        text.append(buffer, received);
    }
    return text;
}

// Runs the program once with short intervals and returns whether its report came out whole.
bool ends_with_a_report(const std::wstring& command_line) {
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    CreatePipe(&read_end, &write_end, &inheritable, 0);
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    const HANDLE own_stderr = GetStdHandle(STD_ERROR_HANDLE);
    SetStdHandle(STD_ERROR_HANDLE, write_end);
    WatchedProgram program;
    const DWORD error = program.start(command_line, shortest_interval_ms);
    SetStdHandle(STD_ERROR_HANDLE, own_stderr);
    CloseHandle(write_end);
    if (error != 0) {
        CloseHandle(read_end);
        return false;
    }
    std::string output;
    std::thread reader([&] { output = read_all(read_end); });
    const Recording recording = record(program);
    const bool has_ended = WaitForSingleObject(program.process(), longest_wait_ms) == WAIT_OBJECT_0;
    if (!has_ended) {
        TerminateProcess(program.process(), 1);
    }
    reader.join();
    CloseHandle(read_end);
    const bool is_whole = has_ended && program.exit_code() == 0 && !recording.scans.empty() &&
                          output.find(exit_report_header) != std::string::npos &&
                          output.find(killed_thread_notice) == std::string::npos &&
                          output.find("\nSummary: ") != std::string::npos;
    if (!is_whole) {
        std::fprintf(stderr, "%s\n", output.c_str());
    }
    return is_whole;
}

int repeat_exits(int round_count, const std::wstring& command_line) {
    int lost_count = 0;
    for (int round = 0; round < round_count; ++round) {
        lost_count += ends_with_a_report(command_line) ? 0 : 1;
    }
    std::fprintf(stderr, "%d runs, %d without a whole report\n", round_count, lost_count);
    check(lost_count == 0, "every run prints its report");
    if (failure_count == 0) {
        std::fprintf(stderr, "HOST OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        return 1;
    }
    const std::wstring mode = argv[1];
    std::wstring command_line = L'"' + std::wstring(argv[2]) + L'"';
    for (int index = 3; index < argc; ++index) {
        command_line += L' ' + std::wstring(argv[index]);
    }
    if (const int round_count = _wtoi(mode.c_str()); round_count > 0) {
        return repeat_exits(round_count, command_line);
    }
    WatchedProgram program;
    const bool is_stuck = mode == L"reader_stuck";
    const DWORD error =
        program.start(command_line, is_stuck ? shortest_interval_ms : scan_interval_ms);
    if (error != 0) {
        std::fprintf(stderr, "HOST FAIL: cannot start the program, error %lu\n", error);
        return 1;
    }
    if (mode == L"frames") {
        wchar_t path[1024];
        GetFullPathNameW(argv[2], static_cast<DWORD>(std::size(path)), path, nullptr);
        check_growing_scans(record(program), path);
    } else if (mode == L"locked_shard") {
        check_locked_shard(record(program));
    } else if (mode == L"reader_gone") {
        check(record(program, 2).scans.size() == 2, "two scans before the reader goes");
        program.disconnect();
    }
    if (WaitForSingleObject(program.process(), longest_wait_ms) != WAIT_OBJECT_0) {
        check(false, "the program ends");
        TerminateProcess(program.process(), 1);
    }
    check(program.exit_code() == 0, "the program exits with 0");
    if (is_stuck) {
        check(record(program).byte_count >= least_full_pipe_size, "the pipe was full");
    }
    if (failure_count == 0) {
        std::fprintf(stderr, "HOST OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}
