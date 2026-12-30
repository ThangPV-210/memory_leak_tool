#include "runtime/leak_lists.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "core/crt_owner.h"
#include "core/module_list.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/exit_gate.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/static_modules.h"
#include "runtime/symbols.h"

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace mlt::runtime {

namespace {

std::atomic<std::uint64_t> last_seq{UINT64_MAX};
std::atomic<bool> had_missed_drop{false};

// The shard lock keeps hooked frees out, but the memory can still go in an unhooked call.
bool read_debug_block(const void* ptr, std::size_t size, core::DebugBlock& parsed) {
    __try {
        return core::parse_debug_block(ptr, size, parsed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

core::ModuleEntry* module_of_stack(std::uint32_t stack_id) {
    const void* caller = nullptr;
    return copy_stack(stack_id, &caller, 1) == 1 ? find_static_module(caller) : nullptr;
}

// Holds a shard lock, so it must not call DbgHelp.
void add_block(const void* ptr, const core::AllocRecord& record, void* context) {
    if (record.seq > last_seq) {
        return;
    }
    LeakLists& lists = *static_cast<LeakLists*>(context);
    if (record.kind != core::BlockKind::heap_block || !lists.has_static_modules) {
        lists.leaks.add(ptr, record);
        return;
    }
    core::ModuleEntry* const module = module_of_stack(record.stack_id);
    if (module == nullptr && record.stack_id != core::invalid_stack_id) {
        lists.leaks.add(ptr, record);
        return;
    }
    core::DebugBlock debug_block{};
    if (read_debug_block(ptr, record.size, debug_block)) {
        if (module != nullptr) {
            module->has_debug_heap = true;
        }
        core::AllocRecord user_record = record;
        user_record.size = debug_block.user_size;
        core::Aggregator& list =
            debug_block.owner == core::BlockOwner::crt ? lists.crt : lists.leaks;
        list.add(ptr, user_record);
        return;
    }
    const bool is_before_start =
        module != nullptr && module->is_exe && record.seq < constructors_start();
    (is_before_start ? lists.before_start : lists.unsure).add(ptr, record);
}

template <class Value>
bool read_code(std::uintptr_t address, Value& value) {
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), &value,
                             sizeof(value), nullptr) != 0;
}

bool is_in_mlt(std::uintptr_t address) {
    const auto base = reinterpret_cast<std::uintptr_t>(&__ImageBase);
    const auto* const headers =
        reinterpret_cast<const IMAGE_NT_HEADERS*>(base + __ImageBase.e_lfanew);
    return address - base < headers->OptionalHeader.SizeOfImage;
}

// call qword ptr [rip+offset], through an import slot that holds a hook.
bool calls_hook(std::uintptr_t return_address) {
    unsigned char code[6];
    std::int32_t offset = 0;
    std::uintptr_t target = 0;
    if (!read_code(return_address - sizeof(code), code) || code[0] != 0xFF || code[1] != 0x15) {
        return false;
    }
    std::memcpy(&offset, code + 2, sizeof(offset));
    return read_code(return_address + offset, target) && is_in_mlt(target);
}

// The start of the function a direct call leads to, or 0 for any other call.
std::uintptr_t direct_target(std::uintptr_t return_address) {
    unsigned char code[5];
    std::int32_t offset = 0;
    if (!read_code(return_address - sizeof(code), code) || code[0] != 0xE8) {
        return 0;
    }
    std::memcpy(&offset, code + 1, sizeof(offset));
    std::uintptr_t target = return_address + offset;
    // Incremental linking puts a jump in between.
    if (read_code(target, code) && code[0] == 0xE9) {
        std::memcpy(&offset, code + 1, sizeof(offset));
        target += sizeof(code) + offset;
    }
    return target;
}

// The function itself comes after the functions inlined into it.
core::CodeFrame function_of(const FrameCode& code) {
    return code.count == 0 ? core::CodeFrame{} : code.frames[code.count - 1];
}

// Without this, a tail call could hide the user's function and make its block look like the CRT's.
bool calls_next(SymbolSession& symbols, const core::ModuleEntry& module, const void* const* frames,
                std::uint32_t index) {
    // The code of an unloaded module is gone, and another module may have taken its place.
    if (!module.is_loaded) {
        return false;
    }
    const std::uintptr_t return_address = core::address_of(frames[index]);
    if (index == 0) {
        return calls_hook(return_address);
    }
    const std::uintptr_t target = direct_target(return_address);
    if (target == 0) {
        return false;
    }
    // Lookups take a return address, so step past the first byte.
    const core::CodeFrame called =
        function_of(symbols.code_at(core::make_frame(target + 1, module.generation)));
    const core::CodeFrame next = function_of(symbols.code_at(frames[index - 1]));
    if (called.function.empty()) {
        return false;
    }
    return called.function == next.function ||
           (core::origin_of(called) == core::CodeOrigin::allocator &&
            core::origin_of(next) == core::CodeOrigin::allocator);
}

core::BlockOwner find_owner(SymbolSession& symbols, const core::ModuleEntry& module,
                            std::uint32_t stack_id) {
    const void* frames[core::max_stack_depth];
    const std::uint32_t depth = copy_stack(stack_id, frames, core::max_stack_depth);
    core::OwnerSearch search;
    for (std::uint32_t index = 0; index < depth; ++index) {
        if (find_static_module(frames[index]) != &module) {
            // Windows only carries callbacks from one function of the module to another.
            if (symbols.resolve(frames[index]).is_library) {
                continue;
            }
            break;
        }
        const FrameCode code = symbols.code_at(frames[index]);
        if (code.count == 0) {
            break;
        }
        const bool is_direct =
            !search.needs_call_check() || calls_next(symbols, module, frames, index);
        for (std::uint32_t inlined = 0; inlined < code.count; ++inlined) {
            if (search.add(code.frames[inlined], is_direct)) {
                return search.finish();
            }
        }
    }
    return search.finish();
}

void sort_out(LeakLists& lists, core::Aggregator& from, SymbolSession* symbols) {
    // Backwards, as moving a group puts the last one in its place.
    for (std::size_t index = from.group_count(); index-- > 0;) {
        const std::uint32_t stack_id = from.group(index).stack_id;
        core::ModuleEntry* const module = module_of_stack(stack_id);
        if (module == nullptr) {
            continue;
        }
        if (module->has_debug_heap) {
            // Every block of the debug CRT has a header, so this is a HeapAlloc of the user.
            from.move_group(index, lists.leaks);
            continue;
        }
        if (symbols == nullptr || !symbols->has_pdb(*module)) {
            continue;
        }
        switch (find_owner(*symbols, *module, stack_id)) {
            case core::BlockOwner::user:
                from.move_group(index, lists.leaks);
                break;
            case core::BlockOwner::crt:
                from.move_group(index, lists.crt);
                break;
            case core::BlockOwner::unknown:
                if (&from != &lists.unsure) {
                    from.move_group(index, lists.unsure);
                }
                break;
        }
    }
}

}  // namespace

LeakLists::LeakLists()
    : leaks(heap_allocator()),
      unsure(heap_allocator()),
      before_start(heap_allocator()),
      crt(heap_allocator()) {}

void close_gate_early(bool caller_in_hook) {
    // Changes that threads log from here on are not applied: a moved block would lose its old
    // record, and its new one is never made.
    apply_late_drops();
    had_missed_drop = has_missed_drop();
    close_exit_gate_for_scan(caller_in_hook);
}

void ignore_blocks_after(std::uint64_t seq) { last_seq = seq; }

bool collect_leaks(LeakLists& lists, SymbolSession* symbols, ScanGate gate) {
    if (gate == ScanGate::leave) {
        apply_late_drops();
    } else if (gate != ScanGate::closed) {
        close_gate_early(gate == ScanGate::close_in_hook);
    }
    // Blocks whose stack is newer than this count were allocated during the report; skip them.
    const std::uint32_t limit = stack_count();
    if (!lists.leaks.reset(limit)) {
        return false;
    }
    // Read once: a /MT DLL may load meanwhile, but the stacks of its blocks are above the limit.
    lists.has_static_modules = static_module_count() != 0;
    if (lists.has_static_modules && (!lists.unsure.reset(limit) ||
                                     !lists.before_start.reset(limit) || !lists.crt.reset(limit))) {
        return false;
    }
    for_each_block(&add_block, &lists);
    if (gate == ScanGate::leave) {
        lists.has_missed_drop = has_missed_drop();
        lists.missed_alloc_count = late_drops.alloc_count();
    } else {
        // The report shows the blocks as they were when the gate closed.
        lists.has_missed_drop = had_missed_drop;
    }
    sort_out(lists, lists.unsure, symbols);
    sort_out(lists, lists.before_start, symbols);
    for (core::Aggregator* const list :
         {&lists.leaks, &lists.unsure, &lists.before_start, &lists.crt}) {
        list->sort_by_bytes();
    }
    return true;
}

}  // namespace mlt::runtime
