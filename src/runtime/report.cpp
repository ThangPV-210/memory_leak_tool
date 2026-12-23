#include "runtime/report.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <optional>

#include "core/aggregator.h"
#include "core/formatter.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/exit_gate.h"
#include "runtime/exit_trap.h"
#include "runtime/hooks_iat.h"
#include "runtime/modules.h"
#include "runtime/pipe_write.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"
#include "runtime/report_snapshot.h"
#include "runtime/runtime.h"
#include "runtime/shutdown_lock.h"
#include "runtime/symbols.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace mlt::runtime {

namespace {

constexpr std::string_view snapshot_cut_notice =
    "[mlt] snapshot cut at its size limit; lower max_groups to fit it\n";
constexpr std::size_t line_capacity = 4096;
// Formatters stop one byte early, leaving room for the newline.
constexpr std::size_t text_capacity = line_capacity - 1;

constexpr const char* style_bold = "\x1b[1m";
constexpr const char* style_warning = "\x1b[33m";
constexpr const char* style_error = "\x1b[31m";
constexpr const char* style_reset = "\x1b[0m";

std::atomic<bool> exit_report_done{false};
// The exe reached its exit point and cached the symbols, but user DLL destructors were pending.
std::atomic<bool> exit_point_passed{false};
// The symbols of the exit report were loaded before exit took the CRT's exit lock.
std::atomic<bool> exit_symbols_ready{false};
std::atomic<bool> exit_symbols_missed{false};
// Why no symbols were loaded; a hooked exit that cannot load them changes it.
enum class MissedSymbols { no_hooked_exit, in_exit_handler, in_dll_main };
std::atomic<MissedSymbols> missed_symbols{MissedSymbols::no_hooked_exit};
// The CRT can hang before DLL destructors run when exit is called while exit handlers run.
std::atomic<bool> exit_is_nested{false};
// mlt.dll detached while user DLL destructors were pending.
std::atomic<bool> detach_passed{false};

// Taken at the exit point, in case a killed thread leaves an mlt lock held. Never freed.
ReportSnapshot exit_snapshot{heap_allocator()};
// Tells an empty snapshot without leaks from one that was never taken.
std::atomic<bool> exit_snapshot_taken{false};
SRWLOCK exit_snapshot_lock = SRWLOCK_INIT;
constexpr ULONGLONG longest_lock_wait_ms = 1000;

// Tells the exit trap whether a report is still missing.
enum class ExitReportState { not_started, printing, printed };
std::atomic<ExitReportState> exit_report_state{ExitReportState::not_started};
std::atomic<bool> trap_tried{false};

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

// Raw module+0xOFFSET form; needs neither DbgHelp nor the loader.
void put_frame(core::Formatter& out, const void* frame) {
    const std::uintptr_t address = core::address_of(frame);
    const core::ModuleEntry* const module = module_list().find_module(frame);
    if (module == nullptr) {
        put_hex(out, address);
        return;
    }
    out.put(core::file_name_of(module->path));
    out.put('+');
    put_hex(out, address - module->identity.base);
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

struct ResolvedStack {
    ResolvedFrame frames[core::max_stack_depth];
    std::uint32_t depth = 0;
    std::uint32_t user_frame_count = 0;
    // First user frame with a source line; null when there is none.
    const ResolvedFrame* location = nullptr;
};

void resolve_stack(SymbolSession& symbols, std::uint32_t stack_id, ResolvedStack& stack) {
    const void* frames[core::max_stack_depth];
    stack.depth = copy_stack(stack_id, frames, core::max_stack_depth);
    for (std::uint32_t index = 0; index < stack.depth; ++index) {
        stack.frames[index] = symbols.resolve(frames[index]);
        if (stack.frames[index].is_library) {
            continue;
        }
        ++stack.user_frame_count;
        if (stack.location == nullptr && *stack.frames[index].file != '\0') {
            stack.location = &stack.frames[index];
        }
    }
}

// Starts a diagnostic with the clickable path(line) location.
void put_location(core::Formatter& out, const ResolvedStack& stack) {
    if (stack.location != nullptr) {
        out.put(stack.location->file);
        out.put('(');
        out.put_decimal(stack.location->line);
        out.put(')');
    } else {
        out.put("mlt ");
    }
    out.put(": ");
}

void write_chain(const ReportOutput& output, const ResolvedStack& stack) {
    char line[line_capacity];
    core::Formatter chain(line, text_capacity);
    chain.put("    ");
    if (stack.depth == 0) {
        chain.put("(unknown stack)");
    }
    // Library frames are dropped unless nothing else is left to show.
    const bool user_frames_only = stack.user_frame_count != 0;
    bool is_first = true;
    for (std::uint32_t index = 0; index < stack.depth; ++index) {
        if (user_frames_only && stack.frames[index].is_library) {
            continue;
        }
        if (!is_first) {
            chain.put(" <- ");
        }
        put_resolved_frame(chain, stack.frames[index]);
        is_first = false;
    }
    emit_line(output, line, chain);
}

void write_group(const ReportOutput& output, SymbolSession& symbols, const core::LeakGroup& group,
                 bool with_stack) {
    ResolvedStack stack;
    resolve_stack(symbols, group.stack_id, stack);
    char line[line_capacity];
    core::Formatter diagnostic(line, text_capacity);
    put_location(diagnostic, stack);
    put_style(diagnostic, output, style_warning);
    diagnostic.put("warning MLT001");
    put_style(diagnostic, output, style_reset);
    diagnostic.put(": ");
    put_group_size(diagnostic, group);
    emit_line(output, line, diagnostic);
    if (with_stack) {
        write_chain(output, stack);
    }
}

void write_raw_chain(const ReportOutput& output, std::uint32_t stack_id) {
    char line[line_capacity];
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(stack_id, frames, core::max_stack_depth);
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

void write_raw_group(const ReportOutput& output, const core::LeakGroup& group) {
    char line[line_capacity];
    core::Formatter size_out(line, text_capacity);
    put_group_size(size_out, group);
    emit_line(output, line, size_out);
    write_raw_chain(output, group.stack_id);
}

// Puts " at " and the place a stack starts, or nothing for an unknown stack.
void put_place(core::Formatter& out, SymbolSession* symbols, std::uint32_t stack_id) {
    if (symbols != nullptr) {
        ResolvedStack stack;
        resolve_stack(*symbols, stack_id, stack);
        if (stack.location != nullptr) {
            out.put(" at ");
            out.put(file_name_of(stack.location->file));
            out.put('(');
            out.put_decimal(stack.location->line);
            out.put(')');
            return;
        }
    }
    const void* first_frame = nullptr;
    if (copy_stack(stack_id, &first_frame, 1) == 1) {
        out.put(" at ");
        put_frame(out, first_frame);
    }
}

void put_error_code(core::Formatter& out, core::ErrorCode code) {
    out.put("MLT00");
    out.put_decimal(static_cast<std::uint64_t>(code));
}

void put_error_title(core::Formatter& out, const core::MemoryError& error) {
    switch (error.code) {
        case core::ErrorCode::double_free:
            out.put("double free of ");
            break;
        case core::ErrorCode::mismatched_free:
            out.put("mismatched free of ");
            break;
        case core::ErrorCode::invalid_free:
            out.put("invalid free of ");
            break;
    }
    put_hex(out, reinterpret_cast<std::uintptr_t>(error.ptr));
}

// Null symbols keep every place in the raw module+0xOFFSET form.
void put_error_details(core::Formatter& out, SymbolSession* symbols,
                       const core::MemoryError& error) {
    out.put(" (");
    if (error.code == core::ErrorCode::invalid_free) {
        out.put("not a live heap block");
    } else {
        out.put_bytes(error.size);
    }
    if (error.code == core::ErrorCode::mismatched_free) {
        out.put(" from ");
        out.put(core::name_of(error.kind));
        put_place(out, symbols, error.alloc_stack_id);
        out.put(", freed with ");
        out.put(core::name_of(error.form));
        if (core::uses_heap_api(error.kind, error.form)) {
            out.put(" on a heap that does not own it");
        }
    } else if (error.code == core::ErrorCode::double_free) {
        const bool knows_free = error.free_stack_id != core::invalid_stack_id;
        const std::uint32_t stack_id = knows_free ? error.free_stack_id : error.alloc_stack_id;
        if (stack_id != core::invalid_stack_id) {
            out.put(knows_free ? ", freed earlier" : ", allocated");
            put_place(out, symbols, stack_id);
        }
    }
    out.put(')');
    if (error.count > 1) {
        out.put(", ");
        out.put_thousands(error.count);
        out.put(" times");
    }
}

// Null symbols print the raw form, for reports that must not call DbgHelp.
void write_error(const ReportOutput& output, SymbolSession* symbols, const core::MemoryError& error,
                 bool with_stack) {
    char line[line_capacity];
    core::Formatter diagnostic(line, text_capacity);
    ResolvedStack stack;
    if (symbols != nullptr) {
        resolve_stack(*symbols, error.stack_id, stack);
        put_location(diagnostic, stack);
    }
    put_style(diagnostic, output, style_error);
    diagnostic.put("error ");
    put_error_code(diagnostic, error.code);
    put_style(diagnostic, output, style_reset);
    diagnostic.put(": ");
    put_error_title(diagnostic, error);
    put_error_details(diagnostic, symbols, error);
    emit_line(output, line, diagnostic);
    if (!with_stack) {
        return;
    }
    if (symbols != nullptr) {
        write_chain(output, stack);
    } else {
        write_raw_chain(output, error.stack_id);
    }
}

void write_errors(const ReportOutput& output, SymbolSession* symbols, bool with_stack) {
    const ErrorCounts counts = error_counts();
    core::MemoryError error{};
    for (std::size_t index = 0; index < counts.listed; ++index) {
        if (copy_error(index, error)) {
            write_error(output, symbols, error, with_stack);
        }
    }
    if (counts.dropped != 0) {
        char line[line_capacity];
        core::Formatter dropped(line, text_capacity);
        dropped.put("... ");
        dropped.put_thousands(counts.dropped);
        dropped.put(" more errors not listed");
        emit_line(output, line, dropped);
    }
}

void add_block(const void* ptr, const core::AllocRecord& record, void* aggregator) {
    static_cast<core::Aggregator*>(aggregator)->add(ptr, record);
}

bool collect_blocks(core::Aggregator& aggregator) {
    apply_late_drops();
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
    banner.put_decimal(hooked_module_count());
    banner.put(" modules");
    emit_line(output, line, banner);
}

// Not a warning, so MSBuild does not count it; near the top, so a cut snapshot keeps it.
void write_mismatch_notice(const ReportOutput& output) {
    if (!has_seen_unhooked_dll()) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put(
        "[mlt] MLT003 is partly off: the program has loaded a DLL that mlt does not track, so some "
        "mismatches of new, delete, malloc and free are not reported");
    emit_line(output, line, notice);
}

// Tells symbols lost to a DbgHelp error from a missing PDB.
void write_symbol_notice(const ReportOutput& output, const SymbolSession& symbols) {
    const std::optional<std::uint32_t> error = symbols.error();
    if (!error) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] DbgHelp could not list the loaded modules (error ");
    put_hex(notice, *error);
    notice.put("), so frames may have no file(line)");
    emit_line(output, line, notice);
}

void write_replaced_dll_notice(const ReportOutput& output, const SymbolSession& symbols) {
    if (!symbols.skipped_replaced_dll()) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put(
        "[mlt] DLLs replaced each other while mlt read symbols, so some frames have no file(line)");
    emit_line(output, line, notice);
}

// One diagnostic per module in every report format, so an empty leak list never looks clean.
void write_static_crt_warnings(const ReportOutput& output) {
    for (std::size_t index = 0; index < static_crt_module_count(); ++index) {
        char line[line_capacity];
        core::Formatter warning(line, text_capacity);
        warning.put("mlt : ");
        put_style(warning, output, style_warning);
        warning.put("warning MLT005");
        put_style(warning, output, style_reset);
        warning.put(": ");
        warning.put(static_crt_module_path(index));
        warning.put(
            " appears to link the C runtime statically (/MT or /MTd); mlt cannot see its malloc "
            "and free calls, so this report is incomplete");
        emit_line(output, line, warning);
    }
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
    header.put(static_crt_module_count() == 0 ? " bytes ====" : " bytes (incomplete) ====");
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

void write_missed_drops(const ReportOutput& output) {
    if (!has_missed_drop()) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    if (is_late_drop_lock_stuck()) {
        notice.put("[mlt] a stopped thread held an mlt lock, so mlt missed some frees");
    } else {
        notice.put("[mlt] other threads freed more than ");
        notice.put_thousands(late_drop_capacity);
        notice.put(" blocks");
    }
    notice.put(" while the process was exiting; some leaks listed here may be false");
    emit_line(output, line, notice);
}

void write_summary(const ReportOutput& output, const core::Aggregator& aggregator) {
    const core::StatsSnapshot stats = stats_snapshot();
    char line[line_capacity];
    core::Formatter summary(line, text_capacity);
    put_style(summary, output, style_bold);
    summary.put("Summary: ");
    summary.put_thousands(aggregator.total_bytes());
    summary.put(" bytes leaked; peak about ");
    summary.put_bytes(stats.peak_bytes);
    summary.put(" (usually within ");
    summary.put_bytes(core::LiveBytes::usual_peak_error);
    summary.put(")");
    summary.put("; ");
    summary.put_thousands(stats.total_allocs);
    summary.put(" allocations");
    const std::uint64_t error_count = error_counts().total;
    if (error_count != 0) {
        summary.put("; ");
        summary.put_thousands(error_count);
        summary.put(" errors");
    }
    if (static_crt_module_count() != 0) {
        summary.put("; incomplete: ");
        summary.put_thousands(static_crt_module_count());
        summary.put(" modules not tracked");
    }
    put_style(summary, output, style_reset);
    emit_line(output, line, summary);
}

// Returns false when the blocks could not be listed.
bool format_raw_report(const ReportOutput& output) {
    const RuntimeState& state = runtime_state();
    write_banner(output, state);
    write_mismatch_notice(output);
    write_static_crt_warnings(output);
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return false;
    }
    write_header(output, aggregator);
    const std::size_t shown_count = shown_group_count(aggregator, state.options.max_groups);
    for (std::size_t index = 0; index < shown_count; ++index) {
        write_raw_group(output, aggregator.group(index));
    }
    write_hidden_groups(output, aggregator, shown_count);
    write_missed_drops(output);
    write_errors(output, nullptr, true);
    write_summary(output, aggregator);
    return true;
}

// A delay-loaded DLL is missing from the exe's import table.
bool exe_delay_loads_mlt() {
    const auto* const base = reinterpret_cast<const unsigned char*>(GetModuleHandleW(nullptr));
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(
        base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const DWORD offset =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT].VirtualAddress;
    if (offset == 0) {
        return false;
    }
    for (auto* import = reinterpret_cast<const IMAGE_DELAYLOAD_DESCRIPTOR*>(base + offset);
         import->DllNameRVA != 0; ++import) {
        if (GetModuleHandleA(reinterpret_cast<const char*>(base + import->DllNameRVA)) ==
            reinterpret_cast<HMODULE>(&__ImageBase)) {
            return true;
        }
    }
    return false;
}

// Only the mlt_lifetime object calls mlt_report_at_exit, so the exe imports it only if linked.
bool exe_has_exit_hook() {
    if (exe_delay_loads_mlt()) {
        return true;
    }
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

// Runs inside a free hook, maybe under the loader lock, so the line is built on the stack.
void write_error_notice(const core::MemoryError& error) {
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] ");
    // Without "error MLT00x:", or MSBuild would count this line as a second error.
    put_error_code(notice, error.code);
    notice.put(' ');
    put_error_title(notice, error);
    notice.put(" at ");
    put_frame(notice, error.caller);
    notice.put('\n');
    write_stderr({line, notice.length()});
}

namespace {

// Returns false when the blocks could not be listed.
bool format_report(const ReportOutput& output, SymbolSession& symbols) {
    const RuntimeState& state = runtime_state();
    const bool is_text = state.options.report == core::ReportFormat::text;
    if (is_text) {
        write_banner(output, state);
    }
    write_symbol_notice(output, symbols);
    write_mismatch_notice(output);
    write_static_crt_warnings(output);
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return false;
    }
    if (is_text) {
        write_header(output, aggregator);
    }
    const std::size_t shown_count = shown_group_count(aggregator, state.options.max_groups);
    for (std::size_t index = 0; index < shown_count; ++index) {
        write_group(output, symbols, aggregator.group(index), is_text);
    }
    write_hidden_groups(output, aggregator, shown_count);
    write_missed_drops(output);
    write_errors(output, &symbols, is_text);
    write_replaced_dll_notice(output, symbols);
    if (is_text) {
        write_summary(output, aggregator);
    }
    return true;
}

bool write_symbolized_report(SymbolSession& symbols, ReportSnapshot* snapshot = nullptr) {
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(state.options.color);
    return format_report({color.enabled(), state.options.debugger_output, snapshot}, symbols);
}

template <class Visitor>
void visit_frames(std::uint32_t stack_id, Visitor visit) {
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(stack_id, frames, core::max_stack_depth);
    for (std::uint32_t index = 0; index < depth; ++index) {
        visit(frames[index]);
    }
}

// Visits the frames of every live block and error.
template <class Visitor>
void visit_live_frames(Visitor visit) {
    core::Aggregator aggregator(heap_allocator());
    if (!collect_blocks(aggregator)) {
        return;
    }
    for (std::size_t index = 0; index < aggregator.group_count(); ++index) {
        visit_frames(aggregator.group(index).stack_id, visit);
    }
    core::MemoryError error{};
    for (std::size_t index = 0; copy_error(index, error); ++index) {
        visit_frames(error.stack_id, visit);
        visit_frames(error.alloc_stack_id, visit);
        visit_frames(error.free_stack_id, visit);
    }
}

// Runs outside the loader lock, so the deferred report needs no DbgHelp.
void cache_live_symbols() {
    SymbolSession symbols;
    visit_live_frames([&symbols](const void* frame) { symbols.resolve(frame); });
}

// ExitProcess has already killed the other threads; a lock one of them held stays held.
bool reclaim_exit_locks(bool needs_symbols) {
    if (!reclaim_late_drop_lock() || !reclaim_registry_locks() || !reclaim_depot_lock()) {
        return false;
    }
    finish_late_drops();
    return !needs_symbols || reclaim_symbol_lock();
}

template <class Visitor>
void visit_lines(std::string_view text, Visitor visit) {
    while (!text.empty()) {
        const std::size_t length = text.find('\n') + 1;
        char line[line_capacity];
        line[text.copy(line, length)] = '\0';
        visit(line, length);
        text.remove_prefix(length);
    }
}

// The debugger gets its copy last, since sending it can take locks of Windows.
void print_lines(const ReportOutput& output, std::string_view text) {
    visit_lines(text, [](const char* line, std::size_t length) { write_stderr({line, length}); });
    exit_report_state = ExitReportState::printed;
    if (output.to_debugger) {
        visit_lines(text, [&output](const char* line, std::size_t length) {
            send_to_debugger(output, line, length);
        });
    }
}

// Formats the whole report before the first line is printed, so a process that Windows ends
// meanwhile has printed nothing and still gets the provisional report. Null symbols print raw.
void write_late_report(SymbolSession* symbols) {
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(symbols != nullptr ? state.options.color : core::ColorMode::never);
    ReportSnapshot text(heap_allocator(), SIZE_MAX);
    ReportOutput output{color.enabled(), state.options.debugger_output, &text};
    const auto format = [&output, symbols] {
        if (symbols != nullptr) {
            format_report(output, *symbols);
        } else {
            format_raw_report(output);
        }
    };
    format();
    exit_report_state = ExitReportState::printing;
    output.snapshot = nullptr;
    if (text.truncated()) {
        // Out of memory, so print line by line.
        format();
    } else {
        print_lines(output, text.text());
    }
    exit_report_state = ExitReportState::printed;
}

// Takes no mlt lock and allocates nothing, so orphaned locks cannot stop it.
void write_exit_snapshot(std::string_view reason) {
    exit_report_state = ExitReportState::printing;
    const std::string_view text = exit_snapshot.text();
    const bool is_skipped = !exit_snapshot_taken || (text.empty() && exit_snapshot.truncated());
    char notice[line_capacity];
    core::Formatter notice_out(notice, text_capacity);
    notice_out.put(is_skipped ? "[mlt] exit report skipped: " : "[mlt] ");
    notice_out.put(reason);
    if (!is_skipped) {
        notice_out.put(text.empty()
                           ? "; no leaks in the snapshot from before DLL destructors ran"
                           : "; printing a snapshot from before DLL destructors ran, so blocks "
                             "they or other threads free are listed too");
    }
    notice_out.put('\n');
    write_stderr({notice, notice_out.length()});
    if (is_skipped) {
        exit_report_state = ExitReportState::printed;
        return;
    }
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(state.options.color);
    print_lines({color.enabled(), state.options.debugger_output}, text);
    if (exit_snapshot.truncated()) {
        write_stderr(snapshot_cut_notice);
    }
}

void write_fallback_reason() {
    if (exit_symbols_missed) {
        char line[line_capacity];
        core::Formatter notice(line, text_capacity);
        notice.put("[mlt] ");
        switch (missed_symbols) {
            case MissedSymbols::no_hooked_exit:
                notice.put("the exit handlers run without a call to exit that mlt hooks");
                break;
            case MissedSymbols::in_exit_handler:
                notice.put("exit was called while exit handlers were running");
                break;
            case MissedSymbols::in_dll_main:
                notice.put("exit was called from DllMain during mlt_report");
                break;
        }
        notice.put("; loading symbols now could hang, so the report has no symbols\n");
        write_stderr({line, notice.length()});
        return;
    }
    write_stderr(exe_has_exit_hook()
                     ? "[mlt] process ended without running atexit; report has no symbols\n"
                     : "[mlt] no exit hook in the exe; report has no symbols\n");
}

bool is_debug_crt_loaded() { return GetModuleHandleW(L"ucrtbased.dll") != nullptr; }

// Prints the deferred report or its snapshot; safe under the loader lock.
void finish_exit_report() {
    if (exit_report_done.exchange(true)) {
        return;
    }
    const bool has_symbols = exit_point_passed;
    // FreeLibrary gets here too, with every thread alive to release its lock.
    if (process_is_exiting() && !reclaim_exit_locks(has_symbols)) {
        write_exit_snapshot("a terminated thread holds an mlt lock");
        return;
    }
    if (has_symbols) {
        // FreeLibrary owns the loader lock, which the report that holds the symbols may wait for.
        SymbolSession symbols(true, SymbolWait::never);
        if (symbols.is_open()) {
            write_late_report(&symbols);
        } else {
            // mlt.dll prints the report when the process detaches it.
            exit_report_done = false;
        }
        return;
    }
    // A detach that started waiting has printed the reason already.
    if (!detach_passed) {
        write_fallback_reason();
    }
    write_late_report(nullptr);
}

// The first snapshot stays; format returns false when it could not list the blocks.
template <class Format>
void take_exit_snapshot(Format format) {
    if (!try_lock_until(exit_snapshot_lock, GetTickCount64() + longest_lock_wait_ms)) {
        return;
    }
    if (!exit_snapshot_taken) {
        exit_snapshot_taken = format();
    }
    ReleaseSRWLockExclusive(&exit_snapshot_lock);
}

// For a report printed with every thread alive; another thread may still end the process.
template <class Print>
void print_exit_report(Print print) {
    exit_report_state = ExitReportState::printing;
    print();
    exit_report_state = ExitReportState::printed;
}

void write_trapped(std::string_view text) {
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if (GetFileType(handle) == FILE_TYPE_PIPE) {
        write_to_pipe(handle, text);
    } else {
        write_stderr(text);
    }
}

// Runs in the exit trap: no allocation, no lock, and stderr is complete before the debugger copy.
void write_trapped_report() {
    if (exit_report_state == ExitReportState::printed) {
        return;
    }
    if (exit_report_state == ExitReportState::printing) {
        write_trapped(
            "\n[mlt] Windows ended the process while mlt was printing: a terminated thread holds a "
            "lock; the report above is not complete\n");
        return;
    }
    if (!exit_snapshot_taken) {
        write_trapped(
            "[mlt] exit report skipped: a terminated thread holds a lock of Windows or the CRT\n");
        return;
    }
    const std::string_view text = exit_snapshot.text();
    // Reading NO_COLOR again could wait for a lock of Windows.
    const bool has_color = text.find('\x1b') != std::string_view::npos;
    const ConsoleColor color(has_color ? core::ColorMode::always : core::ColorMode::never);
    const std::string_view parts[] = {
        "[mlt] provisional exit report, taken before DLL destructors ran, so blocks they free may "
        "be listed; Windows is ending the process, because a terminated thread holds a lock\n",
        text.empty() ? "[mlt] no leaks\n" : text,
        exit_snapshot.truncated() ? snapshot_cut_notice : ""};
    for (const std::string_view part : parts) {
        write_trapped(part);
    }
    if (runtime_state().options.debugger_output && IsDebuggerPresent()) {
        const ReportOutput output{has_color, true};
        for (const std::string_view part : parts) {
            visit_lines(part, [&output](const char* line, std::size_t length) {
                send_to_debugger(output, line, length);
            });
        }
    }
}

void set_report_trap() {
    if (trap_tried.exchange(true)) {
        return;
    }
    switch (set_exit_trap(&write_trapped_report)) {
        case PatchState::unknown_code:
            write_stderr(
                "[mlt] NtTerminateProcess has unknown code, so mlt does not patch it; the exit "
                "report can be lost\n");
            break;
        case PatchState::blocked:
            write_stderr(
                "[mlt] Windows does not let mlt patch NtTerminateProcess; the exit report can be "
                "lost\n");
            break;
        case PatchState::set:
            break;
    }
}

// For a report that must print before the CRT can hang, so it cannot wait for these DLLs.
void write_late_dll_notice() {
    const std::size_t late_count = pending_dll_count();
    if (late_count == 0) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] exit report does not wait for ");
    notice.put_decimal(late_count);
    notice.put(" DLL(s) loaded at run time, so blocks their destructors free may be listed\n");
    write_stderr({line, notice.length()});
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
    if (!runtime_state().is_active) {
        write_stderr("[mlt] inactive, nothing tracked\n");
        return;
    }
    // Held for the whole report, so concurrent reports never interleave their lines.
    SymbolSession symbols;
    write_symbolized_report(symbols);
}

namespace {

// Loads what the exit report needs from DbgHelp.
void prepare_exit_symbols() {
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    const bool owns_loader_lock = holds_loader_lock();
    // Another thread that owns the loader lock may be waiting for the exit lock.
    if (!owns_loader_lock && is_running_exit_handlers()) {
        exit_is_nested = true;
        missed_symbols = MissedSymbols::in_exit_handler;
        return;
    }
    if (exit_symbols_ready) {
        return;
    }
    // In DllMain, the report that holds the symbols may be waiting for this thread.
    SymbolSession symbols(false, owns_loader_lock ? SymbolWait::never : SymbolWait::until_free);
    if (!symbols.is_open()) {
        missed_symbols = MissedSymbols::in_dll_main;
        return;
    }
    // Another thread that called exit may have loaded them while this one waited.
    if (exit_symbols_ready) {
        return;
    }
    visit_live_frames([&symbols](const void* frame) { symbols.load_module(frame); });
    symbols.stop_loading();
    exit_symbols_ready = true;
}

void arm_exit_trap_until(ULONGLONG deadline) {
    const ReentryGuard guard;
    if (exit_report_state == ExitReportState::printed || !runtime_state().is_active ||
        process_is_exiting()) {
        return;
    }
    // An exe without the exit object gets here in exit and once more when the CRT ends the process.
    static std::atomic<bool> has_waited{false};
    if (!exit_report_done && !exit_snapshot_taken && !has_waited.exchange(true) &&
        wait_for_late_drop_lock(deadline) && wait_for_registry_locks(deadline) &&
        wait_for_depot_lock(deadline)) {
        take_exit_snapshot([] { return format_raw_report({false, false, &exit_snapshot}); });
    }
    set_report_trap();
}

}  // namespace

void prepare_at_start() {
    const ReentryGuard guard;
    if (runtime_state().is_active) {
        preload_dbghelp_imports();
    }
}

void on_exit_called() {
    if (exe_has_exit_hook()) {
        prepare_exit_symbols();
    } else {
        // mlt.dll prints without symbols, when it detaches.
        arm_exit_trap();
    }
}

void arm_exit_trap() { arm_exit_trap_until(GetTickCount64() + longest_lock_wait_ms); }

void prepare_process_end() {
    static std::atomic<DWORD> prepared_thread_id{0};
    const DWORD thread_id = GetCurrentThreadId();
    // exit gets here after it closed the gate, and _exit gets here twice.
    if (exiting_thread_id == thread_id || prepared_thread_id.exchange(thread_id) == thread_id) {
        return;
    }
    const ULONGLONG deadline = GetTickCount64() + longest_lock_wait_ms;
    arm_exit_trap_until(deadline);
    // Not before the snapshot: a thread that applies the log could be killed with its lock.
    if (runtime_state().is_active && !process_is_exiting()) {
        close_record_gate(deadline);
    }
}

void write_exit_report() {
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    // The loader lock's owner may be waiting for the exit lock this thread holds.
    if (!exit_symbols_ready && uses_shared_exit(GetModuleHandleW(nullptr))) {
        exit_symbols_missed = true;
        // With DLL destructors pending, mlt.dll prints the report when the process detaches it.
        const bool may_hang = missed_symbols != MissedSymbols::in_dll_main;
        if ((may_hang ? pending_start_dll_count() : pending_dll_count()) != 0) {
            arm_exit_trap();
            if (close_exit_gate(!guard.entered()) || !is_debug_crt_loaded()) {
                return;
            }
        }
        if (!exit_report_done.exchange(true)) {
            write_fallback_reason();
            write_late_dll_notice();
            print_exit_report(
                [] { format_raw_report({false, runtime_state().options.debugger_output}); });
        }
        return;
    }
    if ((exit_is_nested ? pending_start_dll_count() : pending_dll_count()) != 0) {
        // DLL destructors may still free blocks, so print after the last one.
        cache_live_symbols();
        take_exit_snapshot([] {
            SymbolSession symbols(true);
            return write_symbolized_report(symbols, &exit_snapshot);
        });
        set_report_trap();
        // The symbols are cached first, since loading them may outlast the gate.
        if (!close_exit_gate(!guard.entered()) && is_debug_crt_loaded()) {
            // A stuck thread killed with the debug heap lock would end the process silently.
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
        write_late_dll_notice();
        print_exit_report(&write_report);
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
