#include "runtime/watch_collector.h"

#define NOMINMAX
#include <windows.h>

#include <psapi.h>
#include <winternl.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <iterator>

#include "core/module_list.h"
#include "core/stack_depot.h"
#include "core/stack_totals.h"
#include "core/watch_protocol.h"
#include "core/watch_writer.h"
#include "runtime/capture.h"
#include "runtime/modules.h"
#include "runtime/registry.h"
#include "runtime/report.h"

namespace mlt::runtime {

namespace {

constexpr DWORD longest_stats_interval_ms = 5000;
constexpr ULONGLONG default_scan_interval_ms = 30'000;
// Together with a running lock wait, less than longest_stop_wait_ms.
constexpr DWORD exiting_frame_timeout_ms = 100;
constexpr DWORD longest_stop_wait_ms = 200;
constexpr std::size_t max_pipe_path_length = 256;
constexpr DWORD max_module_count = 1024;
constexpr DWORD max_module_path_length = 1024;
constexpr int max_module_list_tries = 3;
constexpr std::size_t pipe_chunk_size = 64 * 1024;
static_assert(shard_count == core::watch_shard_count);

// Set before the thread starts, which closes it.
HANDLE pipe = INVALID_HANDLE_VALUE;
HANDLE stop_event = nullptr;
HANDLE finished_event = nullptr;
ULONGLONG scan_interval_ms = default_scan_interval_ms;
ULONGLONG start_time_ms = 0;
std::atomic<bool> stop_requested{false};
// Set by the thread before it looks at stop_requested, so one that starts late is not waited for.
std::atomic<bool> has_started{false};
std::atomic<HANDLE> last_ended_thread{nullptr};

// Windows ends a process with its last thread, so the thread for mlt_watch must not be the one that
// keeps the program alive.
bool is_last_thread() {
    constexpr auto last_thread_class = static_cast<THREADINFOCLASS>(12);
    ULONG is_last = 0;
    return NtQueryInformationThread(GetCurrentThread(), last_thread_class, &is_last,
                                    sizeof(is_last), nullptr) == 0 &&
           is_last != 0;
}

// Straight from the kernel: ExitProcess may kill the thread anywhere, so it must hold no heap lock.
core::RawAllocator page_allocator() {
    return {[](std::size_t bytes, void*) {
                return VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
            },
            [](void* ptr, void*) { VirtualFree(ptr, 0, MEM_RELEASE); }, nullptr};
}

core::WatchShardMask mask_of(const ScanResult& result, bool has_missed_stacks) {
    core::WatchShardMask mask{};
    const bool may_miss_any = result.stopped_early || result.lost_records || has_missed_stacks;
    for (std::size_t shard = 0; shard < shard_count; ++shard) {
        if (may_miss_any || result.skipped_shards[shard]) {
            mask.words[shard / 64] |= std::uint64_t{1} << (shard % 64);
        }
    }
    return mask;
}

// An address that another module may have had when the list was made gets the mark that keeps
// mlt_watch from naming that one.
const void* frame_to_send(const void* frame, std::size_t listed_swap_count) {
    const core::ModuleList& modules = module_list();
    const core::ModuleEntry* const module = modules.find_module(frame);
    const bool is_replaced = module != nullptr && module->shares_addresses &&
                             (!module->is_loaded || modules.swap_count() != listed_swap_count);
    const bool is_unknown = core::generation_of(frame) == core::unknown_generation;
    return core::make_frame(core::address_of(frame),
                            is_replaced || is_unknown ? core::unknown_generation : 0);
}

class Collector {
public:
    // Returns when the program is exiting, mlt_watch is gone or memory has run out.
    void run();

private:
    // Each returns false once nothing more can be sent.
    bool send_hello();
    bool send_stats();
    bool send_scan();
    void send_exiting();
    bool send_frame() { return write_frame(stop_event, longest_stats_interval_ms); }
    // Gives up on a chunk after the time limit. With an event, only once it is set or no other
    // thread is left.
    bool write_frame(HANDLE cancel_event, DWORD chunk_timeout_ms);
    bool write_chunk(const unsigned char* bytes, DWORD count, HANDLE cancel_event,
                     DWORD timeout_ms);

    std::uint32_t put_modules();
    std::uint32_t put_new_stacks();
    std::uint32_t put_groups();

    core::StackTotals totals_{page_allocator()};
    core::WatchWriter frame_{page_allocator()};
    HANDLE write_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    // Part of a frame was sent, so no other frame can follow.
    bool is_stream_broken_ = false;
    HMODULE modules_[max_module_count];
    // How many module swaps came before the module list of this scan.
    std::size_t listed_swap_count_ = 0;
};

void Collector::run() {
    if (write_event_ == nullptr || !send_hello()) {
        return;
    }
    const ULONGLONG stats_interval_ms =
        std::min<ULONGLONG>(scan_interval_ms, longest_stats_interval_ms);
    ULONGLONG next_stats = GetTickCount64() + stats_interval_ms;
    ULONGLONG next_scan = GetTickCount64() + scan_interval_ms;
    bool is_ending = false;
    while (!(is_ending = stop_requested || is_last_thread())) {
        const ULONGLONG now = GetTickCount64();
        const ULONGLONG next = std::min(next_stats, next_scan);
        if (now < next) {
            WaitForSingleObject(stop_event, static_cast<DWORD>(next - now));
            continue;
        }
        if (now >= next_stats) {
            next_stats = now + stats_interval_ms;
            if (!send_stats()) {
                break;
            }
        }
        if (now >= next_scan) {
            next_scan = now + scan_interval_ms;
            if (!send_scan()) {
                break;
            }
        }
    }
    if (is_ending || stop_requested) {
        send_exiting();
    }
}

bool Collector::send_hello() {
    frame_.begin(core::WatchFrameKind::hello);
    frame_.put(core::WatchHello{core::watch_protocol_version, GetCurrentProcessId()});
    return send_frame();
}

bool Collector::send_stats() {
    core::StatsSnapshot snapshot{};
    const ScanResult result = scan_stats(snapshot, stop_requested);
    if (result.stopped_early) {
        return true;
    }
    frame_.begin(core::WatchFrameKind::stats);
    frame_.put(core::WatchStats{GetTickCount64() - start_time_ms, snapshot.total_allocs,
                                snapshot.total_frees, snapshot.live_blocks, snapshot.live_bytes,
                                snapshot.peak_bytes, mask_of(result, false)});
    return send_frame();
}

bool Collector::send_scan() {
    const bool has_room = totals_.start(stack_count());
    const ScanResult result = scan_blocks(
        [](const void*, const core::AllocRecord& record, void* context) {
            static_cast<core::StackTotals*>(context)->add(record.stack_id, record.size);
        },
        &totals_, stop_requested);
    if (result.stopped_early) {
        return true;
    }
    core::WatchScanHead head{};
    head.uptime_ms = GetTickCount64() - start_time_ms;
    head.skipped_shards = mask_of(result, !has_room || totals_.has_missed());
    frame_.begin(core::WatchFrameKind::scan);
    frame_.put(head);
    head.module_count = put_modules();
    head.stack_count = put_new_stacks();
    head.group_count = put_groups();
    frame_.replace(0, head);
    if (frame_.finish()) {
        for (std::uint32_t stack_id = 0; stack_id < totals_.capacity(); ++stack_id) {
            totals_[stack_id].is_sent |= totals_[stack_id].blocks != 0;
        }
        return send_frame();
    }
    // Too large or no memory: a scan that may miss every block.
    frame_.begin(core::WatchFrameKind::scan);
    head = {};
    head.uptime_ms = GetTickCount64() - start_time_ms;
    head.skipped_shards = mask_of(result, true);
    frame_.put(head);
    return send_frame();
}

void Collector::send_exiting() {
    frame_.begin(core::WatchFrameKind::exiting);
    write_frame(nullptr, exiting_frame_timeout_ms);
}

// Reads the module list as another process would, so it never waits for the loader lock.
std::uint32_t Collector::put_modules() {
    listed_swap_count_ = module_list().swap_count();
    const HANDLE process = GetCurrentProcess();
    DWORD needed_bytes = 0;
    // Fails when another thread loads or unloads a DLL meanwhile.
    for (int tries = 0; !K32EnumProcessModules(process, modules_, sizeof(modules_), &needed_bytes);
         ++tries) {
        if (tries == max_module_list_tries) {
            return 0;
        }
    }
    const DWORD listed_count =
        std::min(needed_bytes / static_cast<DWORD>(sizeof(HMODULE)), max_module_count);
    std::uint32_t put_count = 0;
    for (DWORD index = 0; index < listed_count; ++index) {
        MODULEINFO info{};
        wchar_t path[max_module_path_length];
        const DWORD path_length =
            K32GetModuleFileNameExW(process, modules_[index], path, max_module_path_length);
        if (path_length == 0 ||
            !K32GetModuleInformation(process, modules_[index], &info, sizeof(info))) {
            continue;
        }
        frame_.put(core::WatchModuleHead{reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll),
                                         info.SizeOfImage, path_length, 0});
        frame_.put(path, path_length * sizeof(wchar_t));
        ++put_count;
    }
    return put_count;
}

std::uint32_t Collector::put_new_stacks() {
    std::uint32_t put_count = 0;
    for (std::uint32_t stack_id = 0; stack_id < totals_.capacity(); ++stack_id) {
        if (totals_[stack_id].blocks == 0 || totals_[stack_id].is_sent) {
            continue;
        }
        const void* frames[core::max_stack_depth];
        const std::uint32_t depth = copy_stack(stack_id, frames, core::max_stack_depth);
        for (std::uint32_t index = 0; index < depth; ++index) {
            frames[index] = frame_to_send(frames[index], listed_swap_count_);
        }
        frame_.put(core::WatchStackHead{stack_id, depth});
        frame_.put(frames, depth * sizeof(frames[0]));
        ++put_count;
    }
    return put_count;
}

std::uint32_t Collector::put_groups() {
    std::uint32_t put_count = 0;
    for (std::uint32_t stack_id = 0; stack_id < totals_.capacity(); ++stack_id) {
        const core::StackTotals::Total& total = totals_[stack_id];
        if (total.blocks != 0) {
            frame_.put(core::WatchGroup{total.blocks, total.bytes, stack_id, 0});
            ++put_count;
        }
    }
    return put_count;
}

bool Collector::write_frame(HANDLE cancel_event, DWORD chunk_timeout_ms) {
    if (is_stream_broken_ || !frame_.finish()) {
        return false;
    }
    std::size_t sent = 0;
    while (sent < frame_.size()) {
        const auto count = static_cast<DWORD>(std::min(frame_.size() - sent, pipe_chunk_size));
        if (!write_chunk(frame_.data() + sent, count, cancel_event, chunk_timeout_ms)) {
            is_stream_broken_ = true;
            return false;
        }
        sent += count;
    }
    return true;
}

bool Collector::write_chunk(const unsigned char* bytes, DWORD count, HANDLE cancel_event,
                            DWORD timeout_ms) {
    OVERLAPPED overlapped{};
    overlapped.hEvent = write_event_;
    if (!WriteFile(pipe, bytes, count, nullptr, &overlapped) &&
        GetLastError() != ERROR_IO_PENDING) {
        return false;
    }
    const HANDLE events[] = {write_event_, cancel_event};
    const DWORD event_count = cancel_event != nullptr ? 2 : 1;
    DWORD wait_result = WAIT_TIMEOUT;
    do {
        wait_result = WaitForMultipleObjects(event_count, events, FALSE, timeout_ms);
    } while (wait_result == WAIT_TIMEOUT && cancel_event != nullptr && !is_last_thread());
    if (wait_result != WAIT_OBJECT_0) {
        CancelIoEx(pipe, &overlapped);
    }
    // Windows may use the buffer until this returns.
    DWORD written = 0;
    return GetOverlappedResult(pipe, &overlapped, &written, TRUE) && written == count;
}

// Refuses a path: \\.\pipe\..\C:\file.txt would be a file, which the frames would overwrite.
bool read_pipe_path(wchar_t (&path)[max_pipe_path_length]) {
    constexpr std::size_t prefix_length = std::size(core::watch_pipe_prefix) - 1;
    std::copy_n(core::watch_pipe_prefix, prefix_length, path);
    constexpr DWORD name_capacity = max_pipe_path_length - prefix_length;
    const DWORD name_length =
        GetEnvironmentVariableW(core::watch_pipe_variable, path + prefix_length, name_capacity);
    return name_length != 0 && name_length < name_capacity &&
           std::wcspbrk(path + prefix_length, L"\\/") == nullptr;
}

ULONGLONG read_scan_interval() {
    wchar_t text[16];
    const DWORD length =
        GetEnvironmentVariableW(core::watch_interval_variable, text, std::size(text));
    const ULONGLONG interval =
        length == 0 || length >= std::size(text) ? 0 : std::wcstoull(text, nullptr, 10);
    return interval == 0 ? default_scan_interval_ms : interval;
}

DWORD WINAPI run_collector(void*) {
    // Never left, so nothing the thread allocates is tracked and it never waits at the exit gate.
    enter_reentry_guard();
    // Another thread may get the same id later.
    leave_thread_untracked(0);
    has_started = true;
    if (!stop_requested) {
        Collector collector;
        collector.run();
    }
    // Tells mlt_watch that no more numbers come, also when the program goes on.
    CloseHandle(pipe);
    SetEvent(finished_event);
    // Then the process ends with this code.
    DWORD exit_code = 0;
    if (is_last_thread()) {
        GetExitCodeThread(last_ended_thread, &exit_code);
    }
    return exit_code;
}

void write_unreachable_notice() {
    write_stderr("[mlt] cannot reach mlt_watch, so it does not follow this program\n");
}

}  // namespace

bool is_watch_requested() {
    return GetEnvironmentVariableW(core::watch_pipe_variable, nullptr, 0) != 0;
}

void start_watch_collector() {
    if (!is_watch_requested()) {
        return;
    }
    wchar_t path[max_pipe_path_length];
    if (!read_pipe_path(path)) {
        write_unreachable_notice();
        return;
    }
    // Lets a server that took over the name learn nothing about this user.
    pipe = CreateFileW(path, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                       FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_ANONYMOUS, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        // A child of the watched program finds the pipe taken, which is no error.
        if (GetLastError() != ERROR_PIPE_BUSY) {
            write_unreachable_notice();
        }
        return;
    }
    if (GetFileType(pipe) != FILE_TYPE_PIPE) {
        write_unreachable_notice();
        CloseHandle(pipe);
        return;
    }
    scan_interval_ms = read_scan_interval();
    start_time_ms = GetTickCount64();
    stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    finished_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD thread_id = 0;
    const HANDLE thread =
        stop_event == nullptr || finished_event == nullptr
            ? nullptr
            : CreateThread(nullptr, 0, &run_collector, nullptr, CREATE_SUSPENDED, &thread_id);
    if (thread == nullptr) {
        write_stderr("[mlt] cannot start the thread for mlt_watch\n");
        CloseHandle(pipe);
        return;
    }
    leave_thread_untracked(thread_id);
    ResumeThread(thread);
    CloseHandle(thread);
}

void stop_watch_collector() {
    stop_requested = true;
    // Once the process is exiting, the thread is dead.
    if (!has_started || process_is_exiting()) {
        return;
    }
    SetEvent(stop_event);
    static std::atomic<ULONGLONG> first_deadline{0};
    const ULONGLONG now = GetTickCount64();
    ULONGLONG deadline = 0;
    if (first_deadline.compare_exchange_strong(deadline, now + longest_stop_wait_ms)) {
        deadline = now + longest_stop_wait_ms;
    }
    // Not the thread itself: it needs the loader lock to end, which the caller may own.
    WaitForSingleObject(finished_event, now < deadline ? static_cast<DWORD>(deadline - now) : 0);
}

void note_thread_end() {
    if (!has_started) {
        return;
    }
    const HANDLE process = GetCurrentProcess();
    HANDLE thread = nullptr;
    DuplicateHandle(process, GetCurrentThread(), process, &thread, THREAD_QUERY_LIMITED_INFORMATION,
                    FALSE, 0);
    const HANDLE previous = last_ended_thread.exchange(thread);
    if (previous != nullptr) {
        CloseHandle(previous);
    }
}

}  // namespace mlt::runtime
