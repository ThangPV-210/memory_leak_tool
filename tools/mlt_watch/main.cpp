#define NOMINMAX
#include <windows.h>

#include <share.h>

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "command_line.h"
#include "core/watch_reader.h"
#include "growth_rule.h"
#include "symbolizer.h"
#include "watch_report.h"
#include "watched_program.h"

namespace {

using mlt::watch::Frame;
using mlt::watch::GroupState;
using mlt::watch::GrowthTracker;
using mlt::watch::ReadStatus;
using mlt::watch::Settings;
using mlt::watch::ShardMask;
using mlt::watch::Symbolizer;
using mlt::watch::to_utf8;
using mlt::watch::WatchedProgram;

constexpr int growth_exit_code = 1;
// Apart from the codes that programs use most.
constexpr int own_error_exit_code = 125;
constexpr DWORD connect_notice_ms = 10'000;
constexpr DWORD exit_grace_ms = 2'000;

constexpr const char* usage =
    "usage: mlt_watch [options] program [arguments]\n"
    "Runs a program that links mlt and reports the allocations that keep growing.\n"
    "  --interval N       seconds between two scans, 30 by default\n"
    "  --interval-ms N    the same in milliseconds\n"
    "  --samples N        compares three parts of N scans each, 3 by default, 100 at most\n"
    "  --min-blocks N     smallest growth to report in blocks, 10 by default,\n"
    "  --min-bytes N      or in bytes, 1024 by default; one of the two is enough\n"
    "  --out FILE         also writes the lines of mlt_watch to a file\n"
    "  --fail-on-growth   exits with 1 when the program exits with 0 while a leak still grows\n"
    "Exits with the code of the program, or with 125 when mlt_watch itself fails or, with\n"
    "--fail-on-growth, when its last scans were too incomplete to tell.\n";

// stderr like the reports of mlt, so the output of the program stays clean.
class Output {
public:
    ~Output() {
        if (file_ != nullptr) {
            std::fclose(file_);
        }
    }
    // Not inherited by the program.
    bool open(const std::wstring& path) {
        file_ = _wfsopen(path.c_str(), L"wbN", _SH_DENYWR);
        return file_ != nullptr;
    }

    void write(const std::string& text) {
        // One call, so lines of the program cannot come in between.
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_ERROR_HANDLE), text.data(), static_cast<DWORD>(text.size()),
                  &written, nullptr);
        if (file_ != nullptr) {
            std::fwrite(text.data(), 1, text.size(), file_);
            std::fflush(file_);
        }
    }

private:
    std::FILE* file_ = nullptr;
};

// The program gets Ctrl+C too; mlt_watch stays to print the summary.
BOOL WINAPI ignore_interrupt(DWORD event) {
    return event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT;
}

std::string clock_text() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    char text[8];
    sprintf_s(text, "%02u:%02u", now.wHour, now.wMinute);
    return text;
}

ShardMask to_mask(const mlt::core::WatchShardMask& words) {
    ShardMask mask;
    for (std::size_t shard = 0; shard < mask.size(); ++shard) {
        mask[shard] = ((words.words[shard / 64] >> (shard % 64)) & 1) != 0;
    }
    return mask;
}

class Watch {
public:
    Watch(const Settings& settings, WatchedProgram& program, Output& output)
        : settings_(settings),
          program_(program),
          output_(output),
          symbolizer_(program.process()),
          tracker_(settings.limits) {}

    // Returns the exit code of mlt_watch.
    int run();

private:
    // False when the frame makes no sense.
    bool handle(const Frame& frame);
    bool handle_scan(const Frame& frame);
    void read_frames();
    // No conclusion follows an error.
    void fail(const std::string& problem);

    const Settings& settings_;
    WatchedProgram& program_;
    Output& output_;
    Symbolizer symbolizer_;
    GrowthTracker tracker_;
    std::optional<mlt::core::WatchStats> last_stats_;
    bool has_failed_ = false;
    // The program sent the frame that says it is ending.
    bool has_said_exiting_ = false;
    const mlt::watch::ResolveStack resolve_ = [this](std::uint32_t stack_id) {
        return symbolizer_.resolve(stack_id);
    };
};

bool Watch::handle_scan(const Frame& frame) {
    mlt::core::WatchScan scan;
    if (!mlt::core::read_scan(frame.payload, scan)) {
        return false;
    }
    symbolizer_.add_scan(scan);
    std::vector<mlt::watch::GroupReading> groups;
    for (const mlt::core::WatchGroup& group : scan.groups) {
        groups.push_back({group.stack_id, group.blocks, group.bytes});
    }
    const ShardMask missing = to_mask(scan.head.skipped_shards);
    tracker_.add_scan(groups, missing, scan.head.uptime_ms);
    output_.write(mlt::watch::format_scan(tracker_, missing, clock_text(), resolve_));
    return true;
}

void Watch::fail(const std::string& problem) {
    output_.write("[mlt watch] error: " + problem + '\n');
    has_failed_ = true;
}

bool Watch::handle(const Frame& frame) {
    switch (frame.kind) {
        case mlt::core::WatchFrameKind::hello: {
            mlt::core::WatchHello hello{};
            if (!mlt::core::read_hello(frame.payload, hello)) {
                return false;
            }
            if (hello.protocol_version != mlt::core::watch_protocol_version) {
                fail(
                    "the mlt.dll of the program is of another version; use the mlt_watch.exe that "
                    "came with it");
            }
            return !has_failed_;
        }
        case mlt::core::WatchFrameKind::stats: {
            mlt::core::WatchStats stats{};
            if (!mlt::core::read_stats(frame.payload, stats)) {
                return false;
            }
            last_stats_ = stats;
            return true;
        }
        case mlt::core::WatchFrameKind::scan:
            return handle_scan(frame);
        case mlt::core::WatchFrameKind::exiting:
            has_said_exiting_ = true;
            return true;
    }
    return false;
}

void Watch::read_frames() {
    Frame frame;
    bool has_warned = false;
    while (true) {
        const ReadStatus status =
            program_.read_frame(frame, program_.is_connected() ? INFINITE : connect_notice_ms);
        if (status == ReadStatus::closed) {
            break;
        }
        if (status == ReadStatus::invalid || (status == ReadStatus::frame && !handle(frame))) {
            if (!has_failed_) {
                fail("the program sent data that mlt_watch cannot read, so there is no result");
            }
            break;
        }
        if (status == ReadStatus::timed_out && !program_.is_connected() && !has_warned) {
            output_.write(
                "[mlt watch] still waiting for mlt in the program; the exe must link mlt and load "
                "mlt.dll when it starts\n");
            has_warned = true;
        }
    }
    program_.disconnect();
    if (WaitForSingleObject(program_.process(), exit_grace_ms) == WAIT_TIMEOUT) {
        if (!has_failed_ && !has_said_exiting_) {
            fail("the program stopped sending data while it still runs, so there is no result");
        }
        output_.write("[mlt watch] no more scans come from the program; waiting for it to end\n");
    }
}

int Watch::run() {
    read_frames();
    const auto program_code = static_cast<int>(program_.exit_code());
    if (!program_.is_connected()) {
        fail(
            "mlt never started in the program; the exe must link mlt and load mlt.dll when it "
            "starts");
    } else if (!has_failed_) {
        output_.write(mlt::watch::format_summary(tracker_, last_stats_, resolve_));
        if (!has_said_exiting_) {
            output_.write(
                "[mlt watch] note: these numbers end before the program reported its exit\n");
        }
    }
    if (program_code != 0) {
        return program_code;
    }
    if (has_failed_) {
        return own_error_exit_code;
    }
    if (!settings_.fails_on_growth) {
        return 0;
    }
    if (!tracker_.stacks_in(GroupState::growing).empty()) {
        return growth_exit_code;
    }
    if (tracker_.has_lost_track()) {
        fail("too many of the last scans were incomplete for --fail-on-growth to tell");
        return own_error_exit_code;
    }
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    Output output;
    Settings settings;
    const std::wstring problem =
        mlt::watch::parse_arguments(std::vector<std::wstring>(argv + 1, argv + argc), settings);
    if (settings.wants_help) {
        std::fputs(usage, stdout);
        return 0;
    }
    if (!problem.empty()) {
        output.write("[mlt watch] error: " + to_utf8(problem) + '\n' + usage);
        return own_error_exit_code;
    }
    if (!settings.out_path.empty() && !output.open(settings.out_path)) {
        output.write("[mlt watch] error: cannot write to " + to_utf8(settings.out_path) + '\n');
        return own_error_exit_code;
    }
    SetConsoleCtrlHandler(&ignore_interrupt, TRUE);
    std::vector<std::wstring> command = settings.command;
    command.front() = mlt::watch::find_program(command.front());
    WatchedProgram program;
    const DWORD error = program.start(mlt::watch::make_command_line(command), settings.interval_ms);
    if (error != 0) {
        output.write("[mlt watch] error: cannot run " + to_utf8(settings.command.front()) +
                     ", Windows error " + std::to_string(error) + '\n');
        return own_error_exit_code;
    }
    return Watch(settings, program, output).run();
}
