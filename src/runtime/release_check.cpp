#include "runtime/release_check.h"

#include <atomic>
#include <cstring>

#include "core/freed_table.h"
#include "core/module_list.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/heap_ids.h"
#include "runtime/hooks_iat.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/report.h"

namespace mlt::runtime {

namespace {

constexpr int max_lock_attempts = 1000;
// The debug CRT fills the gap below an aligned block with this byte.
constexpr std::uintptr_t debug_align_gap = 0xedededededededed;
// Alignments MSVC may round the array cookie up to.
constexpr std::size_t cookie_sizes[] = {8, 16, 32, 64};

SRWLOCK error_lock = SRWLOCK_INIT;
core::ErrorLog error_log;

// Imported only by modules that compile mlt_new.cpp.
const void* new_layer_export = nullptr;
const void* self_base = nullptr;
// A module whose layer has another version makes its new and delete look like malloc and free.
std::atomic<bool> layer_mismatch_seen{false};

// Never waits for good: at shutdown a killed thread may hold the lock forever.
class BriefLock {
public:
    explicit BriefLock(SRWLOCK& lock) : lock_(lock) {
        for (int attempt = 0; attempt < max_lock_attempts; ++attempt) {
            if (TryAcquireSRWLockExclusive(&lock_)) {
                held_ = true;
                return;
            }
            SwitchToThread();
        }
    }
    ~BriefLock() {
        if (held_) {
            ReleaseSRWLockExclusive(&lock_);
        }
    }
    BriefLock(const BriefLock&) = delete;
    BriefLock& operator=(const BriefLock&) = delete;

    bool held() const { return held_; }

private:
    SRWLOCK& lock_;
    bool held_ = false;
};

bool is_live_plain_block(const void* ptr, const CrtHeap& heap) {
    return ptr != nullptr &&
           (heap.is_valid_pointer != nullptr ? heap.is_valid_pointer(ptr) != 0
                                             : HeapValidate(GetProcessHeap(), 0, ptr) != FALSE);
}

// _aligned_malloc keeps the address of its plain block just below the aligned one.
// For a bad ptr those bytes may name a foreign live block, so ptr must also fit the layout.
bool is_live_aligned_block(const void* ptr, const CrtHeap& heap) {
    const auto address = reinterpret_cast<std::uintptr_t>(ptr);
    const auto* const header =
        reinterpret_cast<const std::uintptr_t*>(address & ~std::uintptr_t{7});
    // The debug CRT puts a guard gap in between.
    const bool is_debug_crt = heap.is_valid_pointer != nullptr;
    if (is_debug_crt && header[-1] != debug_align_gap) {
        return false;
    }
    void* const base = reinterpret_cast<void*>(is_debug_crt ? header[-2] : header[-1]);
    if (!is_live_plain_block(base, heap)) {
        return false;
    }
    // Wraps to a huge distance when the block lies above ptr.
    return address - reinterpret_cast<std::uintptr_t>(base) <= heap.size_of(base);
}

// True for a block the CRT can free, such as one from a module that is not hooked.
bool is_live_block(const void* ptr, bool aligned, const CrtHeap& heap) {
    __try {
        return aligned ? is_live_aligned_block(ptr, heap) : is_live_plain_block(ptr, heap);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The plain block that the CRT frees for this one. Call only for a live aligned block.
std::uintptr_t plain_block_of(const void* ptr, const CrtHeap& heap) {
    const auto* const header = reinterpret_cast<const std::uintptr_t*>(
        reinterpret_cast<std::uintptr_t>(ptr) & ~std::uintptr_t{7});
    const bool is_debug_crt = heap.is_valid_pointer != nullptr;
    return is_debug_crt ? header[-2] : header[-1];
}

// Call only for a live aligned block. True when its header is left over from a freed block, as mlt
// has a record of another block in the same memory.
bool has_new_owner(const void* ptr, const CrtHeap& heap) {
    core::FreedBlock freed{};
    // A valid block that mlt never saw may lie where a stale record is.
    if (!find_freed_block(ptr, freed)) {
        return false;
    }
    const bool is_debug_crt = heap.is_valid_pointer != nullptr;
    const std::uintptr_t base = plain_block_of(ptr, heap);
    core::AllocRecord record{};
    if (find_block(reinterpret_cast<const void*>(base), record)) {
        // A static CRT gets the memory of its valid aligned blocks from HeapAlloc.
        return record.kind != core::BlockKind::heap_block;
    }
    // The record of an aligned block has its own address, which depends on the alignment.
    const std::uintptr_t first_address = base + (is_debug_crt ? 2 : 1) * sizeof(void*);
    const std::uintptr_t end = base + heap.size_of(reinterpret_cast<void*>(base));
    for (std::uintptr_t alignment = sizeof(void*);; alignment *= 2) {
        const std::uintptr_t address = (first_address + alignment - 1) & ~(alignment - 1);
        if (address >= end) {
            return false;
        }
        if (find_block(reinterpret_cast<const void*>(address), record) &&
            core::is_aligned(record.kind)) {
            return true;
        }
    }
}

// Old heap headers inside an aligned block can make it look plain, so its own header decides.
bool fits_alignment(const void* ptr, bool aligned, const CrtHeap& heap) {
    const bool has_aligned_header = is_live_block(ptr, true, heap);
    return aligned ? has_aligned_header : !has_aligned_header && is_live_block(ptr, false, heap);
}

// RtlPcToFileHeader takes no loader lock, which a hook must not wait for.
bool has_new_layer(const void* address) {
    void* base = nullptr;
    return RtlPcToFileHeader(const_cast<void*>(address), &base) != nullptr &&
           new_layer_export != nullptr &&
           module_imports(static_cast<HMODULE>(base), new_layer_export);
}

// A tail call hides the module that called malloc or free; only call [import slot] names it.
bool is_direct_hook_call(const void* caller) {
    constexpr std::size_t call_size = 6;
    const auto* const code = static_cast<const unsigned char*>(caller);
    if (code[-6] != 0xff || code[-5] != 0x15) {
        return false;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, code - call_size + 2, sizeof(displacement));
    const auto* const slot = reinterpret_cast<void* const*>(code + displacement);
    void* caller_base = nullptr;
    void* slot_base = nullptr;
    RtlPcToFileHeader(const_cast<void*>(caller), &caller_base);
    RtlPcToFileHeader(const_cast<void**>(slot), &slot_base);
    if (caller_base == nullptr || slot_base != caller_base) {
        return false;
    }
    void* target_base = nullptr;
    RtlPcToFileHeader(*slot, &target_base);
    return target_base == self_base;
}

// Without the layer, a module's malloc or free may be its own operator new or delete.
bool is_raw_side_certain(const core::AllocRecord& record, const void* caller) {
    const void* raw_caller = caller;
    // The first frame of the allocation is the return address of its malloc call.
    if (!core::is_operator_new(record.kind) && copy_stack(record.stack_id, &raw_caller, 1) != 1) {
        return false;
    }
    raw_caller = reinterpret_cast<const void*>(core::address_of(raw_caller));
    // Checks the module first: only inside an image are the bytes before the address readable.
    return has_new_layer(raw_caller) && is_direct_hook_call(raw_caller);
}

// An unhooked DLL can free a tracked block and reuse its address. At exit the hooks of Windows
// DLLs can too, once the log for the frees of other threads is full.
bool may_have_stale_records() { return has_seen_unhooked_dll() || has_missed_drop(); }

// With stale records only aligned against plain is still certain: there the block itself tells
// how it was made.
bool is_kind_certain(core::BlockKind kind, core::ReleaseForm form) {
    return core::is_aligned(kind) != core::is_aligned(form) || !may_have_stale_records();
}

bool is_mismatch(const core::AllocRecord& record, core::ReleaseForm form, const void* caller) {
    if (!is_kind_certain(record.kind, form)) {
        return false;
    }
    switch (core::check_pair(record.kind, form)) {
        case core::PairStatus::match:
            return false;
        case core::PairStatus::mismatch:
            return true;
        case core::PairStatus::ambiguous:
            break;
    }
    return !layer_mismatch_seen && is_raw_side_certain(record, caller);
}

// The element count starts the block; it must divide the bytes after the cookie.
bool has_array_cookie(const void* block, std::size_t cookie_size, std::size_t block_size) {
    if (block_size <= cookie_size) {
        return false;
    }
    const std::size_t payload = block_size - cookie_size;
    __try {
        const std::size_t count = *static_cast<const std::size_t*>(block);
        return count != 0 && count <= payload && payload % count == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// delete or free on new T[n] gets the first element, which follows the cookie.
void* find_cookie_block(void* ptr, core::ReleaseForm form) {
    if (reinterpret_cast<std::uintptr_t>(ptr) % sizeof(std::size_t) != 0 ||
        form == core::ReleaseForm::realloc_call) {
        return nullptr;
    }
    for (const std::size_t cookie_size : cookie_sizes) {
        void* const base = static_cast<unsigned char*>(ptr) - cookie_size;
        core::AllocRecord record{};
        if (find_block(base, record) &&
            (record.kind == core::BlockKind::new_array ||
             record.kind == core::BlockKind::aligned_new_array) &&
            has_array_cookie(base, cookie_size, record.size)) {
            return base;
        }
    }
    return nullptr;
}

void log_error(core::MemoryError error) {
    if (error.stack_id == core::invalid_stack_id) {
        error.stack_id = capture_stack(error.caller);
    }
    // After the capture, which looks for the plain address.
    error.caller = tag_frame(error.caller);
    bool is_new = false;
    {
        const BriefLock lock(error_lock);
        is_new = lock.held() && error_log.add(error);
    }
    if (is_new) {
        write_error_notice(error);
    }
}

bool is_array_delete(core::ReleaseForm form) {
    return form == core::ReleaseForm::delete_array ||
           form == core::ReleaseForm::aligned_delete_array;
}

ReleaseAction action_for(bool aligned) {
    return aligned ? ReleaseAction::aligned_free : ReleaseAction::plain_free;
}

ReleaseCheck finish_tracked(void* block, const core::AllocRecord& record, core::ReleaseForm form,
                            const void* caller, std::uint32_t stack_id, bool mismatched) {
    if (mismatched) {
        log_error({core::ErrorCode::mismatched_free, record.kind, form, block, record.size, caller,
                   stack_id, record.stack_id, core::invalid_stack_id, 1});
    }
    return {action_for(core::is_aligned(record.kind)), block, true, record};
}

// For a live aligned block without a record of its own. A static CRT gets such blocks from
// HeapAlloc, so the record is at the plain block.
ReleaseCheck finish_untracked_aligned(void* ptr, const CrtHeap& heap) {
    ReleaseCheck check{ReleaseAction::aligned_free, ptr, false, {}};
    check.plain_block = reinterpret_cast<const void*>(plain_block_of(ptr, heap));
    check.was_tracked = untrack_block(check.plain_block, &check.record);
    return check;
}

void log_refused(const void* ptr, const core::AllocRecord& record, core::ReleaseForm form,
                 const void* caller, std::uint32_t stack_id) {
    log_error({core::ErrorCode::mismatched_free, record.kind, form, ptr, record.size, caller,
               stack_id, record.stack_id, core::invalid_stack_id, 1});
}

// Logs a call that would corrupt the heap; the block is still alive, so its record goes back.
ReleaseCheck refuse_release(void* ptr, const core::AllocRecord& record, core::ReleaseForm form,
                            const void* caller, std::uint32_t stack_id) {
    forget_freed_block(ptr);
    track_block(ptr, record.size, record.stack_id, record.kind, record.heap_id);
    log_refused(ptr, record, form, caller, stack_id);
    return {ReleaseAction::skip, ptr, false, record};
}

bool is_valid_in_heap(HANDLE heap, DWORD flags, const void* ptr) {
    __try {
        return HeapValidate(heap, flags & HEAP_NO_SERIALIZE, ptr) != FALSE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// A block of an unnumbered heap counts as a match, as nothing is known against the call.
bool is_from_heap(const core::AllocRecord& record, HANDLE heap) {
    return record.kind == core::BlockKind::heap_block &&
           (record.heap_id == core::unknown_heap_id || is_id_of_heap(record.heap_id, heap));
}

}  // namespace

void init_release_check(HMODULE self_module) {
    self_base = self_module;
    new_layer_export =
        reinterpret_cast<const void*>(GetProcAddress(self_module, "mlt_new_release"));
}

ReleaseCheck check_release(void* ptr, core::ReleaseForm form, const CrtHeap& heap,
                           const void* caller) {
    // Only the opt-in layer pays for a stack on every free.
    const std::uint32_t stack_id =
        core::is_operator_delete(form) ? capture_stack(caller) : core::invalid_stack_id;
    core::AllocRecord record{};
    const bool aligned = core::is_aligned(form);
    if (untrack_freed_block(ptr, stack_id, record)) {
        // The release CRT uses the process heap, so it can free HeapAlloc blocks from there.
        if (record.kind == core::BlockKind::heap_block) {
            if (!is_live_block(ptr, aligned, heap)) {
                return refuse_release(ptr, record, form, caller, stack_id);
            }
            // HeapAlloc never makes an aligned block, so this one reused the address unseen.
            if (aligned) {
                forget_freed_block(ptr);
                return finish_untracked_aligned(ptr, heap);
            }
            return finish_tracked(ptr, record, form, caller, stack_id, false);
        }
        // A block that fits the call but not its record was freed behind our back and reused.
        if (core::is_aligned(record.kind) != aligned && fits_alignment(ptr, aligned, heap)) {
            forget_freed_block(ptr);
            return aligned ? finish_untracked_aligned(ptr, heap)
                           : ReleaseCheck{ReleaseAction::plain_free, ptr, false, {}};
        }
        return finish_tracked(ptr, record, form, caller, stack_id,
                              is_mismatch(record, form, caller));
    }
    if (!aligned && is_live_block(ptr, false, heap)) {
        return {ReleaseAction::plain_free, ptr, false, record};
    }
    // The array record below may be stale too, so a block that fits the call goes first.
    if (aligned && may_have_stale_records() && is_live_block(ptr, true, heap)) {
        return finish_untracked_aligned(ptr, heap);
    }
    // Before the aligned check: a cookie's unused bytes may hold the header of an old block.
    void* const cookie_block = find_cookie_block(ptr, form);
    // delete[] on the array itself passes the start of the block, so here ptr is just wrong. No
    // resize can start at an element either.
    const bool is_inside_array =
        cookie_block != nullptr &&
        (is_array_delete(form) || form == core::ReleaseForm::aligned_realloc_call);
    if (cookie_block != nullptr && !is_inside_array &&
        untrack_freed_block(cookie_block, stack_id, record)) {
        // Certain even with a stale record: no live block that fits the call starts at ptr.
        return finish_tracked(cookie_block, record, form, caller, stack_id, true);
    }
    if (aligned && !is_inside_array && is_live_block(ptr, true, heap) &&
        !has_new_owner(ptr, heap)) {
        return finish_untracked_aligned(ptr, heap);
    }
    core::MemoryError error{core::ErrorCode::invalid_free,
                            record.kind,
                            form,
                            ptr,
                            0,
                            caller,
                            stack_id,
                            core::invalid_stack_id,
                            core::invalid_stack_id,
                            1};
    core::FreedBlock freed{};
    if (find_freed_block(ptr, freed)) {
        error.code = core::ErrorCode::double_free;
        error.size = freed.size;
        error.alloc_stack_id = freed.alloc_stack_id;
        error.free_stack_id = freed.free_stack_id;
    }
    log_error(error);
    return {ReleaseAction::skip, ptr, false, record};
}

ReleaseCheck check_heap_release(void* ptr, core::ReleaseForm form, HANDLE heap, DWORD flags,
                                const void* caller) {
    core::AllocRecord record{};
    if (!untrack_freed_block(ptr, core::invalid_stack_id, record)) {
        return {ReleaseAction::plain_free, ptr, false, record};
    }
    // The record may be stale and malloc may share the heap, so Windows has the last word.
    if (!is_from_heap(record, heap) && !is_valid_in_heap(heap, flags, ptr)) {
        return refuse_release(ptr, record, form, caller, core::invalid_stack_id);
    }
    return finish_tracked(ptr, record, form, caller, core::invalid_stack_id, false);
}

bool check_heap_resize(const void* ptr, HANDLE heap, DWORD flags, const void* caller) {
    apply_late_drops();
    core::AllocRecord record{};
    if (!find_block(ptr, record) || is_from_heap(record, heap) ||
        is_valid_in_heap(heap, flags, ptr)) {
        return true;
    }
    log_refused(ptr, record, core::ReleaseForm::heap_realloc_call, caller, core::invalid_stack_id);
    return false;
}

void release_block(void* ptr, core::ReleaseForm form, const CrtHeap& heap, const void* caller) {
    const ReleaseCheck check = check_release(ptr, form, heap, caller);
    if (check.action == ReleaseAction::plain_free) {
        heap.free(check.block);
    } else if (check.action == ReleaseAction::aligned_free) {
        heap.aligned_free(check.block);
    }
}

bool note_layer_mismatch() { return !layer_mismatch_seen.exchange(true); }

ErrorCounts error_counts() {
    const BriefLock lock(error_lock);
    return {error_log.size(), error_log.total_count(), error_log.dropped_count()};
}

bool copy_error(std::size_t index, core::MemoryError& error) {
    const BriefLock lock(error_lock);
    if (!lock.held() || index >= error_log.size()) {
        return false;
    }
    error = error_log.at(index);
    return true;
}

}  // namespace mlt::runtime
