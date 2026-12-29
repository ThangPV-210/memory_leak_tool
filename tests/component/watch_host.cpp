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
#include "first_scan.h"
#include "run_again.h"
#include "symbolizer.h"
#include "watched_program.h"

// Usage: MODE PROGRAM [ARGUMENTS]. Stands in for mlt_watch and checks what mlt.dll sends.
// The mode can also be a number: that many runs of watch_exit must all print their whole report.
// After no_leak_ it is the number of runs that must all report no leak.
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
// Longer than any test, so the thread sleeps all the time.
constexpr std::uint64_t idle_interval_ms = 600'000;
// Leaves watch_replaced_dll the time to replace its plugin before the first scan.
constexpr std::uint64_t late_scan_interval_ms = 1000;
constexpr std::size_t least_full_pipe_size = 60 * 1024;
constexpr DWORD longest_wait_ms = 30'000;
constexpr int longest_try_count = 20;
constexpr std::string_view exit_report_header = "==== mlt: 2 leak groups, 200,001 blocks, ";
constexpr std::string_view no_leak_header = "==== mlt: 0 leak groups, 0 blocks, 0 bytes ====\n";
constexpr std::wstring_view no_leak_mode = L"no_leak_";
// Then the report is only the snapshot from before DLL destructors ran.
constexpr std::string_view killed_thread_notice = "a thread did not release an mlt lock in time";

int failure_count = 0;

void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "HOST FAIL: %s\n", what);
        ++failure_count;
    }
}

int report_result() {
    if (failure_count == 0) {
        std::fprintf(stderr, "HOST OK\n");
    }
    return failure_count == 0 ? 0 : 1;
}

struct Recording {
    std::size_t byte_count = 0;
    std::vector<WatchFrameKind> kinds;
    std::vector<WatchScan> scans;
    std::vector<WatchStats> stats;
};

// Reads until the program ends or has sent this many scans.
Recording record(WatchedProgram& program, std::size_t scan_limit = SIZE_MAX) {
    const mlt::watch::UniqueHandle first_scan(
        mlt::test::open_first_scan_event(GetProcessId(program.process())));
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
            SetEvent(first_scan.get());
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
    std::map<std::uint32_t, std::size_t> growth_counts;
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
        check(!scan.modules.empty() && scan.modules.front().path == program_path,
              "the exe is the first module");
    }
    if (recording.scans.empty() || recording.scans.back().modules.empty() ||
        recording.stats.empty()) {
        return;
    }
    // The leak grows most often, and its innermost frame lies in the exe. On a busy PC, the program
    // may not run between two scans.
    std::uint32_t growing_id = 0;
    std::size_t largest_count = 0;
    for (const auto& [stack_id, growth_count] : growth_counts) {
        if (growth_count > largest_count) {
            growing_id = stack_id;
            largest_count = growth_count;
        }
    }
    check(largest_count * 2 > recording.scans.size(), "the leak grows in most scans");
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

// Both leaks have the same address in their stacks, but the first DLL was never sent.
void check_replaced_dll(const Recording& recording) {
    mlt::watch::Symbolizer symbolizer(GetCurrentProcess());
    std::map<std::uint64_t, std::string> first_frames;
    for (const WatchScan& scan : recording.scans) {
        symbolizer.add_scan(scan);
        for (const mlt::core::WatchGroup& group : scan.groups) {
            const std::vector<mlt::watch::SourceFrame> frames = symbolizer.resolve(group.stack_id);
            first_frames[group.bytes] = frames.empty() ? "" : frames.front().text;
        }
    }
    std::fprintf(stderr, "first DLL: %s\nsecond DLL: %s\n", first_frames[24].c_str(),
                 first_frames[40].c_str());
    check(first_frames[24].compare(0, 7, "0x7ff61") == 0,
          "the leak of the first DLL keeps its bare address");
    check(first_frames[40].find("leak_in_second") != std::string::npos,
          "the leak of the second DLL has its name");
}

void check_missing_memory(const Recording& recording) {
    check(!recording.scans.empty(), "scans come without memory for the totals");
    for (const WatchScan& scan : recording.scans) {
        check(skipped_count(scan.head.skipped_shards) == mlt::core::watch_shard_count,
              "a scan without memory says that any block may be missing");
    }
}

void check_early_close(WatchedProgram& program) {
    Frame frame;
    // Much sooner than the program ends, which would close it too.
    constexpr DWORD longest_close_ms = 1000;
    check(program.read_frame(frame, longest_close_ms) == ReadStatus::closed, "the pipe closes");
    check(program.is_connected(), "the program had opened it");
    check(WaitForSingleObject(program.process(), 0) == WAIT_TIMEOUT, "the program still runs");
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
bool ends_with_a_report(const std::wstring& command_line, std::string_view header) {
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
                          output.find(header) != std::string::npos &&
                          output.find(killed_thread_notice) == std::string::npos &&
                          output.find("MLT00") == output.find("MLT001") &&
                          output.find("\nSummary: ") != std::string::npos;
    if (!is_whole) {
        std::fprintf(stderr, "ended: %d, exit code: %lu, scans: %zu, output:\n%s\n", has_ended,
                     program.exit_code(), recording.scans.size(), output.c_str());
    }
    return is_whole;
}

// The program ends with its last own thread, which returns 7.
int check_last_thread(const std::wstring& command_line, bool is_stuck,
                      int tries_left = longest_try_count) {
    WatchedProgram program;
    check(program.start(command_line, is_stuck ? shortest_interval_ms : scan_interval_ms) == 0,
          "the program starts");
    Recording recording;
    if (!is_stuck) {
        recording = record(program);
    }
    if (WaitForSingleObject(program.process(), longest_wait_ms) != WAIT_OBJECT_0) {
        check(false, "the program ends");
        TerminateProcess(program.process(), 1);
    }
    if (program.exit_code() == mlt::test::run_again_exit_code && tries_left > 0) {
        return check_last_thread(command_line, is_stuck, tries_left - 1);
    }
    check(program.exit_code() == 7, "the program keeps its exit code");
    if (is_stuck) {
        check(record(program).byte_count >= least_full_pipe_size, "the pipe was full");
    } else {
        check(!recording.scans.empty() && recording.kinds.back() == WatchFrameKind::exiting,
              "the exit is the last frame");
    }
    return report_result();
}

// Without its early end, a write to the full pipe costs the exit 200 ms. A busy PC can cost as
// much, but hardly every time.
int time_stuck_exits(const std::wstring& command_line) {
    constexpr DWORD longest_exit_ms = 150;
    DWORD shortest_ms = INFINITE;
    for (int count = 0; count < longest_try_count && shortest_ms > longest_exit_ms; ++count) {
        WatchedProgram program;
        check(program.start(command_line, shortest_interval_ms) == 0, "the program starts");
        shortest_ms = std::min(shortest_ms, program.exit_code());
        check(record(program).byte_count >= least_full_pipe_size, "the pipe was full");
    }
    std::fprintf(stderr, "the shortest exit took %lu ms\n", shortest_ms);
    check(shortest_ms <= longest_exit_ms, "the exit does not wait for the reader");
    return report_result();
}

int repeat_exits(int round_count, const std::wstring& command_line, std::string_view header) {
    int lost_count = 0;
    for (int round = 0; round < round_count; ++round) {
        lost_count += ends_with_a_report(command_line, header) ? 0 : 1;
    }
    std::fprintf(stderr, "%d runs, %d without a whole report\n", round_count, lost_count);
    check(lost_count == 0, "every run prints its report");
    return report_result();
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
        return repeat_exits(round_count, command_line, exit_report_header);
    }
    if (mode.compare(0, no_leak_mode.size(), no_leak_mode) == 0) {
        return repeat_exits(_wtoi(mode.c_str() + no_leak_mode.size()), command_line,
                            no_leak_header);
    }
    if (mode == L"stuck_exit_time") {
        return time_stuck_exits(command_line);
    }
    if (mode == L"last_thread" || mode == L"last_thread_stuck") {
        return check_last_thread(command_line, mode == L"last_thread_stuck");
    }
    WatchedProgram program;
    const bool is_stuck = mode == L"reader_stuck" || mode == L"stop_writing";
    const bool is_idle = mode == L"idle" || mode == L"stop_suspended";
    const bool is_late = mode == L"replaced_dll";
    const DWORD error = program.start(command_line, is_stuck  ? shortest_interval_ms
                                                    : is_idle ? idle_interval_ms
                                                    : is_late ? late_scan_interval_ms
                                                              : scan_interval_ms);
    if (error != 0) {
        std::fprintf(stderr, "HOST FAIL: cannot start the program, error %lu\n", error);
        return 1;
    }
    if (mode == L"frames") {
        wchar_t path[1024];
        GetFullPathNameW(argv[2], static_cast<DWORD>(std::size(path)), path, nullptr);
        check_growing_scans(record(program), path);
    } else if (is_late) {
        check_replaced_dll(record(program));
    } else if (mode == L"locked_shard") {
        check_locked_shard(record(program));
    } else if (mode == L"idle") {
        const std::vector<WatchFrameKind> kinds = record(program).kinds;
        check(kinds == std::vector{WatchFrameKind::hello, WatchFrameKind::exiting},
              "an idle thread wakes up to announce the exit");
    } else if (mode == L"no_memory_hello") {
        check_early_close(program);
    } else if (mode == L"no_memory_scan") {
        check_missing_memory(record(program));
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
    return report_result();
}
