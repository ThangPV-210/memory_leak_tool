#include "runtime/report.h"

#include <windows.h>

#include <cstdint>

#include "core/aggregator.h"
#include "core/formatter.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/registry.h"
#include "runtime/runtime.h"

namespace mlt::runtime {

namespace {

constexpr std::size_t line_capacity = 4096;

void write_line(const char* line, const core::Formatter& out) {
    write_stderr({line, out.length()});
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

void add_block(const void* ptr, const core::AllocRecord& record, void* aggregator) {
    static_cast<core::Aggregator*>(aggregator)->add(ptr, record);
}

void write_group(const core::LeakGroup& group) {
    char line[line_capacity];
    core::Formatter size_out(line, line_capacity);
    size_out.put_thousands(group.bytes);
    size_out.put(" bytes in ");
    size_out.put_thousands(group.blocks);
    size_out.put(" blocks (");
    size_out.put_bytes(group.min_size);
    if (group.max_size != group.min_size) {
        size_out.put(" to ");
        size_out.put_bytes(group.max_size);
    }
    size_out.put(" each)\n");
    write_line(line, size_out);

    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(group.stack_id, frames, core::max_stack_depth);
    core::Formatter stack_out(line, line_capacity);
    stack_out.put("    ");
    if (depth == 0) {
        stack_out.put("(no stack)");
    }
    for (std::uint32_t index = 0; index < depth; ++index) {
        if (index != 0) {
            stack_out.put(" <- ");
        }
        put_frame(stack_out, frames[index]);
    }
    stack_out.put('\n');
    write_line(line, stack_out);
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

void write_raw_report() {
    const RuntimeState& state = runtime_state();
    if (!state.is_active) {
        write_stderr("[mlt] inactive, nothing tracked\n");
        return;
    }
    char line[line_capacity];
    core::Formatter banner(line, line_capacity);
    banner.put("[mlt] active: stack_depth=");
    banner.put_decimal(state.options.stack_depth);
    banner.put(", hooked ");
    banner.put_decimal(state.hooked_module_count);
    banner.put(" modules\n");
    write_line(line, banner);

    // Blocks whose stack is newer than this count were allocated during the report; skip them.
    core::Aggregator aggregator(heap_allocator());
    if (!aggregator.reset(stack_count())) {
        write_stderr("[mlt] report failed: out of memory\n");
        return;
    }
    for_each_block(&add_block, &aggregator);
    aggregator.sort_by_bytes();

    core::Formatter header(line, line_capacity);
    header.put("==== mlt: ");
    header.put_thousands(aggregator.group_count());
    header.put(" leak groups, ");
    header.put_thousands(aggregator.total_blocks());
    header.put(" blocks, ");
    header.put_thousands(aggregator.total_bytes());
    header.put(" bytes ====\n");
    write_line(line, header);

    for (std::size_t index = 0; index < aggregator.group_count(); ++index) {
        write_group(aggregator.group(index));
    }

    const core::StatsSnapshot stats = stats_snapshot();
    core::Formatter summary(line, line_capacity);
    summary.put("Summary: ");
    summary.put_thousands(aggregator.total_bytes());
    summary.put(" bytes leaked; peak ");
    summary.put_bytes(stats.peak_bytes);
    summary.put("; ");
    summary.put_thousands(stats.total_allocs);
    summary.put(" allocations\n");
    write_line(line, summary);
}

}  // namespace mlt::runtime
