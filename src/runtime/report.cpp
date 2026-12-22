#include "runtime/report.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "core/aggregator.h"
#include "core/formatter.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/exit_gate.h"
#include "runtime/hooks_iat.h"
#include "runtime/registry.h"
#include "runtime/runtime.h"
#include "runtime/symbols.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace mlt::runtime {

namespace {

constexpr std::size_t line_capacity = 4096;
// Formatters stop one byte early, leaving room for the newline.
constexpr std::size_t text_capacity = line_capacity - 1;

constexpr std::size_t initial_snapshot_capacity = 16 * 1024;
constexpr std::size_t max_snapshot_size = 1024 * 1024;

constexpr const char* style_bold = "\x1b[1m";
constexpr const char* style_warning = "\x1b[33m";
constexpr const char* style_reset = "\x1b[0m";

std::atomic<bool> exit_report_done{false};
// The exe reached its exit point and cached the symbols, but user DLL destructors were pending.
std::atomic<bool> exit_point_passed{false};
// mlt.dll detached while user DLL destructors were pending.
std::atomic<bool> detach_passed{false};

// Report lines kept on the private heap; whole lines past the limit are dropped.
class ReportSnapshot {
public:
    void append(std::string_view line);

    std::string_view text() const { return {text_, length_}; }
    bool truncated() const { return truncated_; }

private:
    char* text_ = nullptr;
    std::size_t length_ = 0;
    std::size_t capacity_ = 0;
    bool truncated_ = false;
};

// Taken at the exit point, in case a killed thread leaves an mlt lock held. Never freed.
ReportSnapshot exit_snapshot;

struct ReportOutput {
    bool use_color;
    bool to_debugger;
    // Collects the lines instead of printing them.
    ReportSnapshot* snapshot = nullptr;
};

// Enables VT colors on a console stderr for one report, then restores the console mode.
class ConsoleColor {
public:
    explicit ConsoleColor(core::ColorMode mode);
    ~ConsoleColor();
    ConsoleColor(const ConsoleColor&) = delete;
    ConsoleColor& operator=(const ConsoleColor&) = delete;

    bool enabled() const { return enabled_; }

private:
    HANDLE handle_ = nullptr;
    DWORD original_mode_ = 0;
    bool restore_mode_ = false;
    bool enabled_ = false;
};

// Any non-empty NO_COLOR value turns automatic color off (no-color.org).
bool is_no_color_set() {
    char value[2];
    return GetEnvironmentVariableA("NO_COLOR", value, sizeof(value)) != 0;
}

ConsoleColor::ConsoleColor(core::ColorMode mode) {
    if (mode == core::ColorMode::never) {
        return;
    }
    handle_ = GetStdHandle(STD_ERROR_HANDLE);
    DWORD current_mode = 0;
    const bool is_console = GetConsoleMode(handle_, &current_mode) != 0;
    if (mode == core::ColorMode::automatic && (!is_console || is_no_color_set())) {
        return;
    }
    if (is_console && (current_mode & ENABLE_VIRTUAL_TERMINAL_PROCESSING) == 0) {
        if (!SetConsoleMode(handle_, current_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            return;
        }
        original_mode_ = current_mode;
        restore_mode_ = true;
    }
    enabled_ = true;
}

ConsoleColor::~ConsoleColor() {
    if (restore_mode_) {
        SetConsoleMode(handle_, original_mode_);
    }
}

void ReportSnapshot::append(std::string_view line) {
    if (truncated_ || length_ + line.size() > max_snapshot_size) {
        truncated_ = true;
        return;
    }
    if (length_ + line.size() > capacity_) {
        // The first capacity already holds the longest line, so doubling always makes room.
        const std::size_t new_capacity = capacity_ == 0 ? initial_snapshot_capacity : capacity_ * 2;
        const core::RawAllocator allocator = heap_allocator();
        auto* const new_text =
            static_cast<char*>(allocator.allocate(new_capacity, allocator.context));
        if (new_text == nullptr) {
            truncated_ = true;
            return;
        }
        if (text_ != nullptr) {
            std::memcpy(new_text, text_, length_);
            allocator.deallocate(text_, allocator.context);
        }
        text_ = new_text;
        capacity_ = new_capacity;
    }
    std::memcpy(text_ + length_, line.data(), line.size());
    length_ += line.size();
}

void put_style(core::Formatter& out, const ReportOutput& output, const char* style) {
    if (output.use_color) {
        out.put(style);
    }
}

// The debugger copy drops the escape sequences.
void send_to_debugger(const ReportOutput& output, const char* line, std::size_t length) {
    if (!output.use_color) {
        OutputDebugStringA(line);
        return;
    }
    char plain[line_capacity];
    std::size_t plain_length = 0;
    for (std::size_t index = 0; index < length; ++index) {
        if (line[index] == '\x1b') {
            while (index < length && line[index] != 'm') {
                ++index;
            }
            continue;
        }
        plain[plain_length++] = line[index];
    }
    plain[plain_length] = '\0';
    OutputDebugStringA(plain);
}

void emit_line(const ReportOutput& output, char* line, const core::Formatter& out) {
    const std::size_t length = out.length();
    line[length] = '\n';
    line[length + 1] = '\0';
    if (output.snapshot != nullptr) {
        output.snapshot->append({line, length + 1});
        return;
    }
    write_stderr({line, length + 1});
    if (output.to_debugger) {
        send_to_debugger(output, line, length + 1);
    }
}

void put_hex(core::Formatter& out, std::uint64_t value) {
    static const char hex_digits[] = "0123456789abcdef";
    out.put("0x");
    int shift = 60;
    while (shift > 0 && ((value >> shift) & 0xf) == 0) {
        shift -= 4;
    }
    for (; shift >= 0; shift -= 4) {
        out.put(hex_digits[(value >> shift) & 0xf]);
    }
}

// Raw module+0xOFFSET form; needs no DbgHelp, so it is safe under the loader lock.
void put_frame(core::Formatter& out, const void* frame) {
    const auto address = reinterpret_cast<std::uintptr_t>(frame);
    HMODULE module = nullptr;
    wchar_t path[MAX_PATH];
    DWORD path_length = 0;
    if (GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            static_cast<LPCWSTR>(frame), &module)) {
        path_length = GetModuleFileNameW(module, path, MAX_PATH);
    }
    if (path_length == 0 || path_length >= MAX_PATH) {
        put_hex(out, address);
        return;
    }
    DWORD name_start = 0;
    for (DWORD index = 0; index < path_length; ++index) {
        if (path[index] == L'\\' || path[index] == L'/') {
            name_start = index + 1;
        }
    }
    char name[MAX_PATH * 3];
    const int name_length = WideCharToMultiByte(CP_UTF8, 0, path + name_start,
                                                static_cast<int>(path_length - name_start), name,
                                                static_cast<int>(sizeof(name)), nullptr, nullptr);
    out.put({name, static_cast<std::size_t>(name_length)});
    out.put('+');
    put_hex(out, address - reinterpret_cast<std::uintptr_t>(module));
}

const char* file_name_of(const char* path) {
    const char* name = path;
    for (const char* cursor = path; *cursor != '\0'; ++cursor) {
        if (*cursor == '\\' || *cursor == '/') {
            name = cursor + 1;
        }
    }
    return name;
}

void put_resolved_frame(core::Formatter& out, const ResolvedFrame& frame) {
    if (*frame.file != '\0') {
        out.put(file_name_of(frame.file));
        out.put('(');
        out.put_decimal(frame.line);
        out.put(')');
        if (*frame.function != '\0') {
            out.put(' ');
            out.put(frame.function);
        }
    } else if (*frame.module_name != '\0') {
        out.put(frame.module_name);
        if (*frame.function != '\0') {
            out.put('!');
            out.put(frame.function);
        } else {
            out.put('+');
            put_hex(out, frame.offset);
        }
    } else {
        put_hex(out, frame.offset);
    }
}

void put_group_size(core::Formatter& out, const core::LeakGroup& group) {
    out.put_thousands(group.bytes);
    out.put(" bytes in ");
    out.put_thousands(group.blocks);
    out.put(" blocks (");
    out.put_bytes(group.min_size);
    if (group.max_size != group.min_size) {
        out.put(" to ");
        out.put_bytes(group.max_size);
    }
    out.put(" each)");
}

// First user frame with a source line becomes the clickable path(line) location.
void write_group(const ReportOutput& output, SymbolSession& symbols, const core::LeakGroup& group,
                 bool with_stack) {
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(group.stack_id, frames, core::max_stack_depth);
    ResolvedFrame resolved[core::max_stack_depth];
    const ResolvedFrame* location = nullptr;
    std::uint32_t user_frame_count = 0;
    for (std::uint32_t index = 0; index < depth; ++index) {
        resolved[index] = symbols.resolve(frames[index]);
        if (resolved[index].is_library) {
            continue;
        }
        ++user_frame_count;
        if (location == nullptr && *resolved[index].file != '\0') {
            location = &resolved[index];
        }
    }

    char line[line_capacity];
    core::Formatter diagnostic(line, text_capacity);
    if (location != nullptr) {
        diagnostic.put(location->file);
        diagnostic.put('(');
        diagnostic.put_decimal(location->line);
        diagnostic.put(')');
    } else {
        diagnostic.put("mlt ");
    }
    diagnostic.put(": ");
    put_style(diagnostic, output, style_warning);
    diagnostic.put("warning MLT001");
    put_style(diagnostic, output, style_reset);
    diagnostic.put(": ");
    put_group_size(diagnostic, group);
    emit_line(output, line, diagnostic);
    if (!with_stack) {
        return;
    }

    core::Formatter chain(line, text_capacity);
    chain.put("    ");
    if (depth == 0) {
        chain.put("(unknown stack)");
    }
    // Library frames are dropped unless nothing else is left to show.
    const bool user_frames_only = user_frame_count != 0;
    bool is_first = true;
    for (std::uint32_t index = 0; index < depth; ++index) {
        if (user_frames_only && resolved[index].is_library) {
            continue;
        }
        if (!is_first) {
            chain.put(" <- ");
        }
        put_resolved_frame(chain, resolved[index]);
        is_first = false;
    }
    emit_line(output, line, chain);
}

void write_raw_group(const ReportOutput& output, const core::LeakGroup& group) {
    char line[line_capacity];
    core::Formatter size_out(line, text_capacity);
    put_group_size(size_out, group);
    emit_line(output, line, size_out);

    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(group.stack_id, frames, core::max_stack_depth);
    core::Formatter stack_out(line, text_capacity);
    stack_out.put("    ");
    if (depth == 0) {
        stack_out.put("(unknown stack)");
    }
    for (std::uint32_t index = 0; index < depth; ++index) {
        if (index != 0) {
            stack_out.put(" <- ");
        }
        put_frame(stack_out, frames[index]);
    }
    emit_line(output, line, stack_out);
}

void add_block(const void* ptr, const core::AllocRecord& record, void* aggregator) {
    static_cast<core::Aggregator*>(aggregator)->add(ptr, record);
}

bool collect_blocks(core::Aggregator& aggregator) {
    // Blocks whose stack is newer than this count were allocated during the report; skip them.
    if (!aggregator.reset(stack_count())) {
        write_stderr("[mlt] report failed: out of memory\n");
        return false;
    }
    for_each_block(&add_block, &aggregator);
    aggregator.sort_by_bytes();
    return true;
}

void write_banner(const ReportOutput& output, const RuntimeState& state) {
    char line[line_capacity];
    core::Formatter banner(line, text_capacity);
    banner.put("[mlt] active: stack_depth=");
    banner.put_decimal(state.options.stack_depth);
    banner.put(", hooked ");
    banner.put_decimal(state.hooked_module_count);
    banner.put(" modules");
    emit_line(output, line, banner);
}

void write_header(const ReportOutput& output, const core::Aggregator& aggregator) {
    char line[line_capacity];
    core::Formatter header(line, text_capacity);
    put_style(header, output, style_bold);
    header.put("==== mlt: ");
    header.put_thousands(aggregator.group_count());
    header.put(" leak groups, ");
    header.put_thousands(aggregator.total_blocks());
    header.put(" blocks, ");
    header.put_thousands(aggregator.total_bytes());
    header.put(" bytes ====");
    put_style(header, output, style_reset);
    emit_line(output, line, header);
}

// max_groups=0 lists every group.
std::size_t shown_group_count(const core::Aggregator& aggregator, std::uint32_t max_groups) {
    const std::size_t group_count = aggregator.group_count();
    return max_groups == 0 || max_groups > group_count ? group_count : max_groups;
}

void write_hidden_groups(const ReportOutput& output, const core::Aggregator& aggregator,
                         std::size_t shown_count) {
    const std::size_t group_count = aggregator.group_count();
    if (shown_count == group_count) {
        return;
    }
    std::uint64_t hidden_bytes = 0;
    for (std::size_t index = shown_count; index < group_count; ++index) {
        hidden_bytes += aggregator.group(index).bytes;
    }
    char line[line_capacity];
    core::Formatter hidden(line, text_capacity);
    hidden.put("... ");
    hidden.put_thousands(group_count - shown_count);
    hidden.put(" more leak groups (");
    hidden.put_thousands(hidden_bytes);
    hidden.put(" bytes) not shown; raise max_groups to list them");
    emit_line(output, line, hidden);
}

void write_summary(const ReportOutput& output, const core::Aggregator& aggregator) {
    const core::StatsSnapshot stats = stats_snapshot();
    char line[line_capacity];
    core::Formatter summary(line, text_capacity);
    put_style(summary, output, style_bold);
    summary.put("Summary: ");
    summary.put_thousands(aggregator.total_bytes());
    summary.put(" bytes leaked; peak ");
    summary.put_bytes(stats.peak_bytes);
    summary.put("; ");
    summary.put_thousands(stats.total_allocs);
    summary.put(" allocations");
    put_style(summary, output, style_reset);
    emit_line(output, line, summary);
}

void write_raw_report(const RuntimeState& state) {
    const ReportOutput output{false, state.options.debugger_output};
    write_banner(output, state);
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return;
    }
    write_header(output, aggregator);
    const std::size_t shown_count = shown_group_count(aggregator, state.options.max_groups);
    for (std::size_t index = 0; index < shown_count; ++index) {
        write_raw_group(output, aggregator.group(index));
    }
    write_hidden_groups(output, aggregator, shown_count);
    write_summary(output, aggregator);
}

// Only the mlt_lifetime object calls mlt_report_at_exit, so the exe imports it only if linked.
bool exe_has_exit_hook() {
    const FARPROC exit_hook =
        GetProcAddress(reinterpret_cast<HMODULE>(&__ImageBase), "mlt_report_at_exit");
    return exit_hook != nullptr &&
           module_imports(GetModuleHandleW(nullptr), reinterpret_cast<const void*>(exit_hook));
}

}  // namespace

void write_stderr(std::string_view text) {
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return;
    }
    DWORD written = 0;
    WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
}

namespace {

void write_symbolized_report(bool cache_only, ReportSnapshot* snapshot = nullptr) {
    const RuntimeState& state = runtime_state();
    if (!state.is_active) {
        write_stderr("[mlt] inactive, nothing tracked\n");
        return;
    }
    // Held for the whole report, so concurrent reports never interleave their lines.
    SymbolSession symbols(cache_only);
    const ConsoleColor color(state.options.color);
    const ReportOutput output{color.enabled(), state.options.debugger_output, snapshot};
    const bool is_text = state.options.report == core::ReportFormat::text;
    if (is_text) {
        write_banner(output, state);
    }
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return;
    }
    if (is_text) {
        write_header(output, aggregator);
    }
    const std::size_t shown_count = shown_group_count(aggregator, state.options.max_groups);
    for (std::size_t index = 0; index < shown_count; ++index) {
        write_group(output, symbols, aggregator.group(index), is_text);
    }
    write_hidden_groups(output, aggregator, shown_count);
    if (is_text) {
        write_summary(output, aggregator);
    }
}

// Resolves every live stack outside the loader lock, so the deferred report needs no DbgHelp.
void cache_live_symbols() {
    SymbolSession symbols;
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return;
    }
    const void* frames[core::max_stack_depth];
    for (std::size_t index = 0; index < aggregator.group_count(); ++index) {
        const std::uint32_t depth =
            copy_stack(aggregator.group(index).stack_id, frames, core::max_stack_depth);
        for (std::uint32_t frame = 0; frame < depth; ++frame) {
            symbols.resolve(frames[frame]);
        }
    }
}

// ExitProcess has already killed the other threads; a lock one of them held stays held.
bool reclaim_exit_locks(bool needs_symbols) {
    return reclaim_registry_locks() && reclaim_depot_lock() &&
           (!needs_symbols || reclaim_symbol_lock());
}

// Takes no mlt lock and allocates nothing, so orphaned locks cannot stop it.
void write_exit_snapshot(std::string_view reason) {
    std::string_view text = exit_snapshot.text();
    char notice[line_capacity];
    core::Formatter notice_out(notice, text_capacity);
    notice_out.put(text.empty() ? "[mlt] exit report skipped: " : "[mlt] ");
    notice_out.put(reason);
    if (!text.empty()) {
        notice_out.put(
            "; printing a snapshot from before DLL destructors ran, so blocks they or other "
            "threads free are listed too");
    }
    notice_out.put('\n');
    write_stderr({notice, notice_out.length()});
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(state.options.color);
    const ReportOutput output{color.enabled(), state.options.debugger_output};
    while (!text.empty()) {
        const std::size_t length = text.find('\n');
        char line[line_capacity];
        core::Formatter out(line, text_capacity);
        out.put(text.substr(0, length));
        emit_line(output, line, out);
        text.remove_prefix(length + 1);
    }
    if (exit_snapshot.truncated()) {
        write_stderr("[mlt] snapshot cut at its size limit; lower max_groups to fit it\n");
    }
}

void write_fallback_reason() {
    write_stderr(exe_has_exit_hook()
                     ? "[mlt] process ended without running atexit; report has no symbols\n"
                     : "[mlt] no exit hook in the exe; report has no symbols\n");
}

// Prints the deferred report or its snapshot; safe under the loader lock.
void finish_exit_report() {
    if (exit_report_done.exchange(true)) {
        return;
    }
    const bool has_symbols = exit_point_passed;
    if (!reclaim_exit_locks(has_symbols)) {
        write_exit_snapshot("a terminated thread holds an mlt lock");
        return;
    }
    if (has_symbols) {
        write_symbolized_report(true);
        return;
    }
    // A detach that started waiting has printed the reason already.
    if (!detach_passed) {
        write_fallback_reason();
    }
    write_raw_report(runtime_state());
}

void write_pending_warning(std::size_t pending_count) {
    char line[line_capacity];
    core::Formatter warning(line, text_capacity);
    warning.put("[mlt] exit report waits for ");
    warning.put_decimal(pending_count);
    warning.put(" DLL(s) to finish their destructors\n");
    write_stderr({line, warning.length()});
}

}  // namespace

// Every entry point holds a guard, so blocks DbgHelp allocates during a report are not tracked.
void write_report() {
    const ReentryGuard guard;
    write_symbolized_report(false);
}

void write_exit_report() {
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    if (pending_dll_count() != 0) {
        // DLL destructors may still free blocks, so print after the last one.
        cache_live_symbols();
        write_symbolized_report(true, &exit_snapshot);
        // The symbols are cached first, since loading them may outlast the gate.
        if (!close_exit_gate(!guard.entered())) {
            // The stuck thread may hold the CRT heap lock, which would end the process silently.
            if (!exit_report_done.exchange(true)) {
                write_exit_snapshot("a thread is still inside a CRT call after 1 second");
            }
            return;
        }
        exit_point_passed = true;
        if (pending_dll_count() != 0) {
            return;
        }
    }
    if (!exit_report_done.exchange(true)) {
        write_report();
    }
}

void write_fallback_report() {
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    const std::size_t pending_count = pending_dll_count();
    // With an orphaned lock, waiting for the destructors cannot improve the report.
    if (pending_count == 0 || !reclaim_exit_locks(exit_point_passed)) {
        finish_exit_report();
        return;
    }
    if (!exit_point_passed) {
        write_fallback_reason();
    }
    write_pending_warning(pending_count);
    detach_passed = true;
}

void on_dll_destructors_starting() {
    const ReentryGuard guard;
    if (!process_is_exiting() || reclaim_exit_locks(exit_point_passed)) {
        return;
    }
    // Print before the destructors: they are user code that may end the process.
    if (exit_point_passed || detach_passed) {
        finish_exit_report();
    }
}

void on_dll_destructors_done() {
    const ReentryGuard guard;
    if ((exit_point_passed || detach_passed) && pending_dll_count() == 0) {
        finish_exit_report();
    }
}

}  // namespace mlt::runtime
