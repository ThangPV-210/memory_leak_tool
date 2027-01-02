#include "runtime/report.h"

#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <optional>

#include "core/aggregator.h"
#include "core/formatter.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/debug_output.h"
#include "runtime/exit_gate.h"
#include "runtime/exit_trap.h"
#include "runtime/hooks_iat.h"
#include "runtime/leak_lists.h"
#include "runtime/modules.h"
#include "runtime/pipe_write.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"
#include "runtime/report_snapshot.h"
#include "runtime/runtime.h"
#include "runtime/shutdown_lock.h"
#include "runtime/static_modules.h"
#include "runtime/symbols.h"
#include "runtime/watch_collector.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace mlt::runtime {

namespace {

constexpr std::string_view snapshot_cut_notice =
    "[mlt] snapshot cut at its size limit; lower max_groups to fit it\n";
constexpr std::size_t line_capacity = 4096;
// Formatters stop one byte early, leaving room for the newline.
constexpr std::size_t text_capacity = line_capacity - 1;

constexpr std::string_view unsure_note = "; may belong to the C runtime";
constexpr std::string_view crt_note = "; held by the C runtime";
constexpr std::string_view before_start_note = "; from before the global constructors ran";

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
enum class MissedSymbols { no_hooked_exit, in_exit_handler, in_dll_main, in_other_report };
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

// Tells the exit trap whether a report is still missing.
enum class ExitReportState { not_started, printing, printed };
std::atomic<ExitReportState> exit_report_state{ExitReportState::not_started};
std::atomic<bool> trap_tried{false};

struct ReportOutput {
    bool use_color;
    bool to_debugger;
    // Collects the lines instead of printing them.
    ReportSnapshot* snapshot = nullptr;
    // Collects the printed lines for the debugger.
    ReportSnapshot* debugger_copy = nullptr;
    // For a call of mlt_report.
    bool is_requested = false;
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

// A thread stuck in mlt_report may own the lock of Windows that OutputDebugString waits for.
bool wants_debugger_output() {
    return runtime_state().options.debugger_output &&
           missed_symbols != MissedSymbols::in_other_report;
}

// The debugger copy drops the escape sequences.
void send_to_debugger(DebugOutput& debug, const ReportOutput& output, const char* line,
                      std::size_t length) {
    if (!output.use_color) {
        debug.send(line);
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
    debug.send(plain);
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
    if (output.debugger_copy != nullptr) {
        output.debugger_copy->append({line, length + 1});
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

// Null symbols print the raw form of the stack instead of the resolved one.
void write_stack(const ReportOutput& output, const SymbolSession* symbols,
                 const ResolvedStack& stack, std::uint32_t stack_id) {
    if (symbols != nullptr) {
        write_chain(output, stack);
    } else {
        write_raw_chain(output, stack_id);
    }
}

struct GroupStyle {
    // A leak is a warning; a block that only crt_blocks=1 lists is a note, which MSBuild ignores.
    bool is_leak;
    bool with_stack;
    std::string_view note;
};

// Null symbols print the raw form.
void write_group(const ReportOutput& output, SymbolSession* symbols, const core::LeakGroup& group,
                 const GroupStyle& group_style) {
    ResolvedStack stack;
    if (symbols != nullptr) {
        resolve_stack(*symbols, group.stack_id, stack);
    }
    char line[line_capacity];
    core::Formatter diagnostic(line, text_capacity);
    put_location(diagnostic, stack);
    if (group_style.is_leak) {
        put_style(diagnostic, output, style_warning);
        diagnostic.put("warning MLT001");
        put_style(diagnostic, output, style_reset);
        diagnostic.put(": ");
    } else {
        diagnostic.put("note: ");
    }
    put_group_size(diagnostic, group);
    diagnostic.put(group_style.note);
    emit_line(output, line, diagnostic);
    if (group_style.with_stack) {
        write_stack(output, symbols, stack, group.stack_id);
    }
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
    }
    put_location(diagnostic, stack);
    put_style(diagnostic, output, style_error);
    diagnostic.put("error ");
    put_error_code(diagnostic, error.code);
    put_style(diagnostic, output, style_reset);
    diagnostic.put(": ");
    put_error_title(diagnostic, error);
    put_error_details(diagnostic, symbols, error);
    emit_line(output, line, diagnostic);
    if (with_stack) {
        write_stack(output, symbols, stack, error.stack_id);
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

bool collect_or_warn(LeakLists& lists, SymbolSession* symbols, ScanGate gate = ScanGate::leave) {
    if (collect_leaks(lists, symbols, gate)) {
        return true;
    }
    write_stderr("[mlt] report failed: out of memory\n");
    return false;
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

// For late DLLs whose allocations the lists below lack.
void write_untracked_dll_notices(const ReportOutput& output) {
    const std::size_t unlisted_count = unlisted_dll_count();
    if (unlisted_count == 0) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] not tracked: ");
    notice.put_thousands(unlisted_count);
    notice.put(" DLL load(s) at run time, because ");
    if (module_list().size() >= module_list().limit()) {
        notice.put("mlt already lists ");
        notice.put_thousands(module_list().size());
        notice.put(" modules, and the limit is ");
        notice.put_thousands(module_list().limit());
    } else {
        notice.put("mlt had no memory to list them");
    }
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

void write_skipped_dll_notice(const ReportOutput& output, const SymbolSession& symbols) {
    if (!symbols.skipped_dll()) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] a DLL was loaded while mlt read symbols, so some frames have no file(line)");
    emit_line(output, line, notice);
}

std::uint64_t unsure_blocks_of(const LeakLists& lists, const core::ModuleEntry& module) {
    std::uint64_t blocks = 0;
    for (std::size_t index = 0; index < lists.unsure.group_count(); ++index) {
        const core::LeakGroup& group = lists.unsure.group(index);
        const void* caller = nullptr;
        if (copy_stack(group.stack_id, &caller, 1) == 1 && is_in_module(caller, module)) {
            blocks += group.blocks;
        }
    }
    return blocks;
}

// One diagnostic per module in every report format, so an empty leak list never looks clean.
void write_static_crt_warnings(const ReportOutput& output, const LeakLists& lists,
                               SymbolSession* symbols) {
    const core::ModuleList& modules = module_list();
    for (std::size_t index = 0; index < modules.size(); ++index) {
        core::ModuleEntry& module = modules.at(index);
        if (!module.has_static_crt) {
            continue;
        }
        std::uint64_t unsure_blocks = 0;
        if (module.is_hooked) {
            const bool has_pdb = symbols != nullptr && module.is_loaded && symbols->has_pdb(module);
            unsure_blocks = has_pdb ? 0 : unsure_blocks_of(lists, module);
            if (unsure_blocks == 0) {
                continue;
            }
        }
        char line[line_capacity];
        core::Formatter warning(line, text_capacity);
        warning.put("mlt : ");
        put_style(warning, output, style_warning);
        // Two codes, so turning off the one for missing symbols keeps the one for missing leaks.
        warning.put(module.is_hooked ? "warning MLT007" : "warning MLT005");
        put_style(warning, output, style_reset);
        warning.put(": ");
        warning.put(module.path);
        warning.put(" appears to link the C runtime statically (/MT or /MTd)");
        if (!module.is_hooked) {
            warning.put(
                " and could not be hooked; its leaks are missing, so this report is incomplete");
        } else {
            warning.put(!module.is_loaded       ? " and was unloaded; "
                        : symbols == nullptr    ? " and this report has no symbols; "
                        : module.lookup_skipped ? " and was loaded while mlt read symbols; "
                                                : " and has no matching PDB; ");
            warning.put_thousands(unsure_blocks);
            warning.put(" listed blocks may belong to the C runtime");
        }
        emit_line(output, line, warning);
    }
}

void write_detach_order_notices(const ReportOutput& output) {
    const core::ModuleList& modules = module_list();
    for (std::size_t index = 0; index < modules.size(); ++index) {
        const core::ModuleEntry& module = modules.at(index);
        if (!module.is_hooked || !module.outlives_mlt || !module.is_loaded) {
            continue;
        }
        char line[line_capacity];
        core::Formatter notice(line, text_capacity);
        notice.put("[mlt] ");
        notice.put(module.path);
        notice.put(
            " starts before mlt.dll, so blocks that it frees after the exit report may be listed");
        emit_line(output, line, notice);
    }
}

// Counts every module that mlt knows it does not track, whatever the reason.
bool has_untracked_module() {
    return has_seen_unhooked_dll() || unhooked_static_module_count() != 0;
}

void write_header(const ReportOutput& output, const LeakLists& lists) {
    char line[line_capacity];
    core::Formatter header(line, text_capacity);
    put_style(header, output, style_bold);
    header.put("==== mlt: ");
    header.put_thousands(lists.leaks.group_count() + lists.unsure.group_count());
    header.put(" leak groups, ");
    header.put_thousands(lists.leaks.total_blocks() + lists.unsure.total_blocks());
    header.put(" blocks, ");
    header.put_thousands(lists.leaks.total_bytes() + lists.unsure.total_bytes());
    header.put(has_untracked_module() ? " bytes (incomplete) ====" : " bytes ====");
    put_style(header, output, style_reset);
    emit_line(output, line, header);
}

struct GroupTotals {
    std::size_t groups = 0;
    std::uint64_t blocks = 0;
    std::uint64_t bytes = 0;
};

void add_groups(GroupTotals& totals, const core::Aggregator& list, std::size_t first_index,
                std::size_t end_index) {
    for (std::size_t index = first_index; index < end_index; ++index) {
        ++totals.groups;
        totals.blocks += list.group(index).blocks;
        totals.bytes += list.group(index).bytes;
    }
}

// Counts the groups that max_groups and min_bytes leave out.
struct GroupQuota {
    std::size_t left;
    std::uint64_t min_bytes = 0;
    GroupTotals over_max{};
    GroupTotals below_min{};
};

// Null symbols print the raw form.
void write_groups(const ReportOutput& output, SymbolSession* symbols, const core::Aggregator& list,
                  const GroupStyle& group_style, GroupQuota& quota) {
    const std::size_t kept_count = list.count_at_least(quota.min_bytes);
    const std::size_t shown_count = kept_count < quota.left ? kept_count : quota.left;
    for (std::size_t index = 0; index < shown_count; ++index) {
        write_group(output, symbols, list.group(index), group_style);
    }
    quota.left -= shown_count;
    add_groups(quota.over_max, list, shown_count, kept_count);
    add_groups(quota.below_min, list, kept_count, list.group_count());
}

void write_hidden_groups(const ReportOutput& output, const GroupQuota& quota) {
    char line[line_capacity];
    if (quota.over_max.groups != 0) {
        core::Formatter hidden(line, text_capacity);
        hidden.put("... ");
        hidden.put_thousands(quota.over_max.groups);
        hidden.put(" more leak groups (");
        hidden.put_thousands(quota.over_max.bytes);
        hidden.put(" bytes) not shown; raise max_groups to list them");
        emit_line(output, line, hidden);
    }
    // Without this line, a report that min_bytes empties could look clean.
    if (quota.below_min.groups != 0) {
        core::Formatter hidden(line, text_capacity);
        hidden.put("... ");
        hidden.put_thousands(quota.below_min.groups);
        hidden.put(" more leak groups (");
        hidden.put_thousands(quota.below_min.blocks);
        hidden.put(" blocks, ");
        hidden.put_thousands(quota.below_min.bytes);
        hidden.put(" bytes) below min_bytes not shown");
        emit_line(output, line, hidden);
    }
}

void write_missed_drops(const ReportOutput& output, const LeakLists& lists) {
    if (!lists.has_missed_drop) {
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

// Without this line, a report during the exit could look clean.
void write_missed_allocs(const ReportOutput& output, const LeakLists& lists) {
    if (output.is_requested ? !late_drops.has_allocs() : lists.missed_alloc_count == 0) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    if (output.is_requested) {
        notice.put(
            "[mlt] the process is exiting; this report may miss blocks that other threads "
            "allocated since then");
    } else {
        notice.put("[mlt] about ");
        notice.put_thousands(lists.missed_alloc_count);
        notice.put(
            " blocks that other threads allocated while the process was exiting are not listed");
    }
    emit_line(output, line, notice);
}

void write_unlisted_blocks(const ReportOutput& output, const core::Aggregator& list,
                           std::string_view text, bool is_listed) {
    if (list.total_blocks() == 0) {
        return;
    }
    char line[line_capacity];
    core::Formatter notice(line, text_capacity);
    notice.put("[mlt] ");
    notice.put_thousands(list.total_blocks());
    notice.put(" blocks, ");
    notice.put_thousands(list.total_bytes());
    notice.put(" bytes ");
    notice.put(text);
    notice.put(is_listed ? "; listed above as notes"
                         : "; not listed, MLT_OPTIONS=crt_blocks=1 lists them");
    emit_line(output, line, notice);
}

// Null symbols print the raw form.
void write_lists(const ReportOutput& output, SymbolSession* symbols, const LeakLists& lists,
                 bool with_stack) {
    const core::Options& options = runtime_state().options;
    // max_groups=0 lists every group.
    const std::size_t max_groups = options.max_groups == 0 ? SIZE_MAX : options.max_groups;
    GroupQuota leak_quota{max_groups, options.min_bytes};
    write_groups(output, symbols, lists.leaks, {true, with_stack, {}}, leak_quota);
    write_groups(output, symbols, lists.unsure, {true, with_stack, unsure_note}, leak_quota);
    write_hidden_groups(output, leak_quota);
    if (options.crt_blocks) {
        GroupQuota note_quota{max_groups};
        write_groups(output, symbols, lists.before_start, {false, with_stack, before_start_note},
                     note_quota);
        write_groups(output, symbols, lists.crt, {false, with_stack, crt_note}, note_quota);
        write_hidden_groups(output, note_quota);
    }
    write_missed_drops(output, lists);
    write_missed_allocs(output, lists);
    write_unlisted_blocks(output, lists.crt, "are held by the C runtime", options.crt_blocks);
    write_unlisted_blocks(output, lists.before_start,
                          "come from before the global constructors ran, and without symbols mlt "
                          "cannot tell whose they are",
                          options.crt_blocks);
}

void write_summary(const ReportOutput& output, const LeakLists& lists) {
    const core::StatsSnapshot stats = stats_snapshot();
    char line[line_capacity];
    core::Formatter summary(line, text_capacity);
    put_style(summary, output, style_bold);
    summary.put("Summary: ");
    summary.put_thousands(lists.leaks.total_bytes() + lists.unsure.total_bytes());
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
    const std::size_t unhooked_count = unhooked_static_module_count();
    if (unhooked_count != 0) {
        summary.put("; incomplete: ");
        summary.put_thousands(unhooked_count);
        summary.put(" modules not tracked");
    }
    put_style(summary, output, style_reset);
    emit_line(output, line, summary);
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

// Null symbols print the raw form. Returns false when the blocks could not be listed.
bool format_report(const ReportOutput& output, SymbolSession* symbols,
                   ScanGate gate = ScanGate::leave) {
    const RuntimeState& state = runtime_state();
    const bool is_text = state.options.report == core::ReportFormat::text;
    if (is_text) {
        write_banner(output, state);
    }
    if (symbols != nullptr) {
        write_symbol_notice(output, *symbols);
    }
    write_mismatch_notice(output);
    write_untracked_dll_notices(output);
    write_detach_order_notices(output);
    LeakLists lists;
    if (!collect_or_warn(lists, symbols, gate)) {
        return false;
    }
    write_static_crt_warnings(output, lists, symbols);
    if (is_text) {
        write_header(output, lists);
    }
    write_lists(output, symbols, lists, is_text);
    write_errors(output, symbols, is_text);
    if (symbols != nullptr) {
        write_skipped_dll_notice(output, *symbols);
    }
    if (is_text) {
        write_summary(output, lists);
    }
    return true;
}

bool format_raw_report(const ReportOutput& output) { return format_report(output, nullptr); }

bool write_symbolized_report(SymbolSession& symbols, ReportSnapshot* snapshot) {
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(state.options.color);
    return format_report({color.enabled(), state.options.debugger_output, snapshot}, &symbols);
}

template <class Visitor>
void visit_frames(std::uint32_t stack_id, Visitor visit) {
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(stack_id, frames, core::max_stack_depth);
    for (std::uint32_t index = 0; index < depth; ++index) {
        visit(frames[index]);
    }
}

// Visits the frames of every live block and error. Symbols also sort out the static CRT's blocks.
template <class Visitor>
void visit_live_frames(SymbolSession* symbols, Visitor visit) {
    LeakLists lists;
    if (!collect_or_warn(lists, symbols)) {
        return;
    }
    const bool skips_crt = symbols != nullptr && !runtime_state().options.crt_blocks;
    for (const core::Aggregator* const list :
         {&lists.leaks, &lists.unsure, &lists.before_start, &lists.crt}) {
        if (skips_crt && list == &lists.crt) {
            continue;
        }
        for (std::size_t index = 0; index < list->group_count(); ++index) {
            visit_frames(list->group(index).stack_id, visit);
        }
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
    visit_live_frames(&symbols, [&symbols](const void* frame) { symbols.resolve(frame); });
}

// A suspended thread may keep a lock that a report needs. Checked first at exit, as the report
// itself waits without a limit.
bool can_read_records() {
    if (has_lost_records()) {
        return false;
    }
    if (wait_for_registry_locks() && wait_for_depot_lock()) {
        return true;
    }
    give_up_records();
    return false;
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

void send_lines(const ReportOutput& output, std::string_view text) {
    DebugOutput debug;
    visit_lines(text, [&debug, &output](const char* line, std::size_t length) {
        send_to_debugger(debug, output, line, length);
    });
    if (debug.has_lost_lines()) {
        write_stderr(
            "[mlt] a program that reads debug output did not respond in time, so it misses lines "
            "of this report\n");
    }
}

// The debugger gets its copy last, since sending it can take locks of Windows.
void print_lines(const ReportOutput& output, std::string_view text) {
    visit_lines(text, [](const char* line, std::size_t length) { write_stderr({line, length}); });
    exit_report_state = ExitReportState::printed;
    if (output.to_debugger) {
        send_lines(output, text);
    }
}

// Prints line by line; the debugger gets its copy last here, too.
template <class Format>
void print_report(ReportOutput output, bool is_exit_report, Format format) {
    ReportSnapshot copy(heap_allocator(), SIZE_MAX);
    if (output.to_debugger) {
        output.debugger_copy = &copy;
    }
    format(output);
    if (is_exit_report) {
        exit_report_state = ExitReportState::printed;
    }
    send_lines(output, copy.text());
    if (copy.truncated()) {
        write_stderr("[mlt] out of memory, so the debugger misses lines of this report\n");
    }
    copy.release();
}

// Formats the whole report before the first line is printed, so a process that Windows ends
// meanwhile has printed nothing and still gets the provisional report. Null symbols print raw.
void write_late_report(SymbolSession* symbols) {
    const RuntimeState& state = runtime_state();
    const ConsoleColor color(symbols != nullptr ? state.options.color : core::ColorMode::never);
    ReportSnapshot text(heap_allocator(), SIZE_MAX);
    ReportOutput output{color.enabled(), wants_debugger_output(), &text};
    const auto format = [symbols](const ReportOutput& target) { format_report(target, symbols); };
    format(output);
    exit_report_state = ExitReportState::printing;
    output.snapshot = nullptr;
    if (text.truncated()) {
        // Out of memory, so print line by line.
        print_report(output, true, format);
    } else {
        print_lines(output, text.text());
    }
    exit_report_state = ExitReportState::printed;
}

// True for a thread that was suspended, terminated or never got to run.
constexpr std::string_view held_lock_reason = "a thread did not release an mlt lock in time";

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
    const ConsoleColor color(runtime_state().options.color);
    print_lines({color.enabled(), wants_debugger_output()}, text);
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
            case MissedSymbols::in_other_report:
                notice.put("another thread did not finish mlt_report in time");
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
        write_exit_snapshot(held_lock_reason);
        return;
    }
    if (!process_is_exiting() && !can_read_records()) {
        write_exit_snapshot(held_lock_reason);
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
void write_trapped_report(LONG status) {
    if (exit_report_state == ExitReportState::printed) {
        return;
    }
    // Windows ends the process with it when a thread waits for a lock that a killed thread held.
    constexpr LONG orphaned_lock_status = static_cast<LONG>(0xC000004B);
    const bool has_orphaned_lock = status == orphaned_lock_status;
    if (exit_report_state == ExitReportState::printing) {
        write_trapped(
            has_orphaned_lock
                ? "\n[mlt] Windows ended the process while mlt was printing: a terminated thread "
                  "holds a lock; the report above is not complete\n"
                : "\n[mlt] the process ended while mlt was printing; the report above is not "
                  "complete\n");
        return;
    }
    if (!exit_snapshot_taken) {
        write_trapped(
            has_orphaned_lock
                ? "[mlt] exit report skipped: a terminated thread holds a lock of Windows or the "
                  "CRT\n"
                : "[mlt] exit report skipped: the process ended before DLL destructors had "
                  "finished\n");
        return;
    }
    const std::string_view text = exit_snapshot.text();
    // Reading NO_COLOR again could wait for a lock of Windows.
    const bool has_color = text.find('\x1b') != std::string_view::npos;
    const ConsoleColor color(has_color ? core::ColorMode::always : core::ColorMode::never);
    const std::string_view parts[] = {
        has_orphaned_lock
            ? "[mlt] provisional exit report, taken before DLL destructors ran, so blocks they "
              "free may be listed; Windows is ending the process, because a terminated thread "
              "holds a lock\n"
            : "[mlt] provisional exit report, taken before DLL destructors ran, so blocks they "
              "free may be listed; the process ends before they have finished\n",
        text.empty() ? "[mlt] no leaks\n" : text,
        exit_snapshot.truncated() ? snapshot_cut_notice : ""};
    for (const std::string_view part : parts) {
        write_trapped(part);
    }
    if (wants_debugger_output() && IsDebuggerPresent()) {
        const ReportOutput output{has_color, true};
        for (const std::string_view part : parts) {
            send_lines(output, part);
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

// A static CRT gives no sign when its DLL has run its destructors, but the DLL detaches before
// mlt.dll unless it was loaded first.
std::size_t waited_dll_count() { return pending_dll_count() + loaded_static_dll_count(); }

std::size_t waited_start_dll_count() {
    return pending_start_dll_count() + loaded_static_start_dll_count();
}

// For a report that must print before the CRT can hang, so it cannot wait for these DLLs.
void write_late_dll_notice() {
    const std::size_t late_count = waited_dll_count();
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
    static std::atomic<bool> has_warned{false};
    if (has_warned.exchange(true)) {
        return;
    }
    char line[line_capacity];
    core::Formatter warning(line, text_capacity);
    warning.put("[mlt] exit report waits for ");
    warning.put_decimal(pending_count);
    warning.put(" DLL(s) to finish their destructors\n");
    write_stderr({line, warning.length()});
}

// A late DLL detaches before mlt.dll, and its destructors may end or block the process.
void warn_of_late_dlls() {
    const std::size_t waited_count = waited_dll_count();
    if (waited_count > waited_start_dll_count()) {
        write_pending_warning(waited_count);
    }
}

// Every entry point holds a guard, so blocks DbgHelp allocates during a report are not tracked.
void write_live_report(bool is_exit_report, ScanGate gate = ScanGate::leave) {
    const ReentryGuard guard;
    if (!runtime_state().is_active) {
        write_stderr("[mlt] inactive, nothing tracked\n");
        return;
    }
    // Before the exit, a report waits for as long as the program would.
    const bool may_be_blocked = has_lost_records() || record_gate_thread_id != 0;
    if (may_be_blocked && !can_read_records()) {
        write_stderr("[mlt] report skipped: a thread did not release an mlt lock in time\n");
        return;
    }
    if (record_gate_thread_id != 0 && !wait_for_symbol_lock()) {
        write_stderr("[mlt] report skipped: another thread did not finish mlt_report in time\n");
        return;
    }
    // Held for the whole report, so concurrent reports never interleave their lines.
    SymbolSession symbols;
    const core::Options& options = runtime_state().options;
    const ConsoleColor color(options.color);
    ReportOutput output{color.enabled(), options.debugger_output};
    output.is_requested = !is_exit_report;
    print_report(output, is_exit_report, [&symbols, gate](const ReportOutput& target) {
        format_report(target, &symbols, gate);
    });
}

}  // namespace

void write_report() { write_live_report(false); }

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
    // Checked before the symbol lock, whose owner may wait for the same suspended thread.
    if (!can_read_records()) {
        return;
    }
    if (!owns_loader_lock && !wait_for_symbol_lock()) {
        missed_symbols = MissedSymbols::in_other_report;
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
    visit_live_frames(nullptr, [&symbols](const void* frame) { symbols.load_module(frame); });
    symbols.stop_loading();
    exit_symbols_ready = true;
}

bool must_wait_for_dlls(bool ignores_late_dlls) {
    return (ignores_late_dlls ? waited_start_dll_count() : waited_dll_count()) != 0;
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
        wait_for_late_drop_lock(deadline) && can_read_records()) {
        take_exit_snapshot([] { return format_raw_report({false, false, &exit_snapshot}); });
    }
    set_report_trap();
}

}  // namespace

void prepare_at_start() {
    mark_constructors_start();
    const ReentryGuard guard;
    if (runtime_state().is_active) {
        preload_dbghelp_imports();
        start_watch_collector();
    }
}

void warn_if_unwatchable(bool is_loaded_late) {
    if (is_watch_requested() && (is_loaded_late || !exe_has_exit_hook())) {
        write_stderr(
            "[mlt] mlt_watch cannot follow this program: the exe must link mlt and load mlt.dll "
            "when it starts\n");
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
    stop_watch_collector();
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
    stop_watch_collector();
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    // The loader lock's owner may be waiting for the exit lock this thread holds.
    bool may_use_symbols = exit_symbols_ready || !uses_shared_exit(GetModuleHandleW(nullptr));
    // Without records there is nothing to print with symbols.
    if (may_use_symbols && can_read_records() && !wait_for_symbol_lock()) {
        missed_symbols = MissedSymbols::in_other_report;
        may_use_symbols = false;
    }
    if (!may_use_symbols) {
        exit_symbols_missed = true;
        // With DLL destructors pending, mlt.dll prints the report when the process detaches it.
        const bool may_hang = missed_symbols != MissedSymbols::in_dll_main;
        if (must_wait_for_dlls(may_hang)) {
            arm_exit_trap();
            // Without records there is no later report to wait for.
            if (!has_lost_records() &&
                (close_exit_gate(!guard.entered()) || !is_debug_crt_loaded())) {
                warn_of_late_dlls();
                return;
            }
        }
        if (!exit_report_done.exchange(true)) {
            if (!can_read_records()) {
                write_exit_snapshot(held_lock_reason);
                return;
            }
            write_fallback_reason();
            write_late_dll_notice();
            print_exit_report(
                [] { print_report({false, wants_debugger_output()}, true, &format_raw_report); });
        }
        return;
    }
    ScanGate gate = guard.entered() ? ScanGate::close : ScanGate::close_in_hook;
    bool waits_for_dlls = must_wait_for_dlls(exit_is_nested);
    // A block has no record while a thread resizes it, so let those calls finish first. The gate
    // closes only right before the scan: it does not hold the threads of /MT modules and Windows
    // DLLs, but hides their new blocks and fills the log with their changes.
    if (static_module_count() == 0 && !waits_for_dlls && has_late_dlls() && can_read_records()) {
        // A thread may be loading a DLL again, and one with blocks from before the gate is waited
        // for.
        close_gate_early(gate == ScanGate::close_in_hook);
        gate = ScanGate::closed;
        const std::uint64_t gate_seq = __rdtsc();
        waits_for_dlls = must_wait_for_dlls(exit_is_nested);
        if (!waits_for_dlls) {
            ignore_blocks_after(gate_seq);
        }
    }
    if (waits_for_dlls) {
        if (!can_read_records()) {
            if (!exit_report_done.exchange(true)) {
                write_exit_snapshot(held_lock_reason);
            }
            return;
        }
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
        if (must_wait_for_dlls(false)) {
            warn_of_late_dlls();
            return;
        }
        gate = ScanGate::leave;
    }
    if (!exit_report_done.exchange(true)) {
        if (can_read_records()) {
            write_late_dll_notice();
            print_exit_report([gate] { write_live_report(true, gate); });
        } else {
            write_exit_snapshot(held_lock_reason);
        }
    }
}

void write_fallback_report() {
    const ReentryGuard guard;
    if (exit_report_done || !runtime_state().is_active) {
        return;
    }
    // A late DLL that is still pending never started, so its destructors will not run.
    const std::size_t pending_count = pending_start_dll_count();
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
    if (exit_point_passed && !detach_passed && loaded_static_dll_count() != 0) {
        // mlt.dll prints the report when it detaches.
        return;
    }
    const std::size_t pending_count =
        detach_passed ? pending_start_dll_count() : pending_dll_count();
    if ((exit_point_passed || detach_passed) && pending_count == 0) {
        finish_exit_report();
    }
}

}  // namespace mlt::runtime
