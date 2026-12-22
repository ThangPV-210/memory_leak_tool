#include "runtime/release_check.h"

#include <cstring>

#include "core/freed_table.h"
#include "core/stack_depot.h"
#include "runtime/capture.h"
#include "runtime/hooks_iat.h"
#include "runtime/registry.h"
#include "runtime/report.h"

namespace mlt::runtime {

namespace {

constexpr std::size_t freed_lock_count = 64;
constexpr int max_lock_attempts = 1000;
// Alignments MSVC may round the array cookie up to.
constexpr std::size_t cookie_sizes[] = {8, 16, 32, 64};

// One cache line each, so frees on different threads do not contend.
struct FreedLock {
    SRWLOCK lock = SRWLOCK_INIT;
    char padding[64 - sizeof(SRWLOCK)] = {};
};

FreedLock freed_locks[freed_lock_count];
core::FreedBlock* freed_slots = nullptr;

SRWLOCK error_lock = SRWLOCK_INIT;
core::ErrorLog error_log;

// Imported only by modules that compile mlt_new.cpp.
const void* new_layer_export = nullptr;
const void* self_base = nullptr;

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

SRWLOCK& freed_lock_of(const void* ptr) {
    return freed_locks[core::FreedTable::slot_of(ptr) % freed_lock_count].lock;
}

void remember_freed(const void* ptr, const core::AllocRecord& record, std::uint32_t free_stack_id) {
    if (freed_slots == nullptr) {
        return;
    }
    const BriefLock lock(freed_lock_of(ptr));
    if (lock.held()) {
        core::FreedTable(freed_slots).remember(ptr, record, free_stack_id);
    }
}

bool find_freed(const void* ptr, core::FreedBlock& found) {
    if (freed_slots == nullptr) {
        return false;
    }
    const BriefLock lock(freed_lock_of(ptr));
    return lock.held() && core::FreedTable(freed_slots).find(ptr, found);
}

// _aligned_malloc keeps the address of the real block just below the aligned one.
const void* aligned_block_base(const void* ptr, const CrtHeap& heap) {
    const auto address = reinterpret_cast<std::uintptr_t>(ptr) & ~(sizeof(void*) - 1);
    // The debug CRT puts a guard gap in between.
    const std::size_t distance = heap.is_valid_pointer != nullptr ? 2 : 1;
    return reinterpret_cast<const void* const*>(address)[-static_cast<std::ptrdiff_t>(distance)];
}

// True for a block the CRT can free, such as one from a module that is not hooked.
bool is_live_block(const void* ptr, bool aligned, const CrtHeap& heap) {
    __try {
        const void* const base = aligned ? aligned_block_base(ptr, heap) : ptr;
        if (base == nullptr) {
            return false;
        }
        return heap.is_valid_pointer != nullptr ? heap.is_valid_pointer(base) != 0
                                                : HeapValidate(GetProcessHeap(), 0, base) != FALSE;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// RtlPcToFileHeader takes no loader lock, which a hook must not wait for.
bool has_new_layer(const void* address) {
    void* base = nullptr;
    return RtlPcToFileHeader(const_cast<void*>(address), &base) != nullptr &&
           new_layer_export != nullptr &&
           module_imports(static_cast<HMODULE>(base), new_layer_export);
}

// A tail call hides the module that called free, so only call [import slot] names it for sure.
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
    if (core::is_operator_new(record.kind)) {
        return is_direct_hook_call(caller) && has_new_layer(caller);
    }
    const void* allocator = nullptr;
    return copy_stack(record.stack_id, &allocator, 1) == 1 && has_new_layer(allocator);
}

bool is_mismatch(const core::AllocRecord& record, core::ReleaseForm form, const void* caller) {
    switch (core::check_pair(record.kind, form)) {
        case core::PairStatus::match:
            return false;
        case core::PairStatus::mismatch:
            return true;
        case core::PairStatus::ambiguous:
            break;
    }
    return is_raw_side_certain(record, caller);
}

// The element count starts the block; it must divide the bytes after the cookie.
bool has_array_cookie(const void* block, std::size_t cookie_size, std::size_t block_size) {
    if (block_size <= cookie_size) {
        return false;
    }
    const std::size_t payload = block_size - cookie_size;
    const std::size_t count = *static_cast<const std::size_t*>(block);
    return count != 0 && count <= payload && payload % count == 0;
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
    bool is_new = false;
    {
        const BriefLock lock(error_lock);
        is_new = lock.held() && error_log.add(error);
    }
    if (is_new) {
        write_error_notice(error);
    }
}

ReleaseAction action_for(bool aligned) {
    return aligned ? ReleaseAction::aligned_free : ReleaseAction::plain_free;
}

ReleaseCheck finish_tracked(void* block, const core::AllocRecord& record, core::ReleaseForm form,
                            const void* caller, std::uint32_t stack_id) {
    remember_freed(block, record, stack_id);
    if (is_mismatch(record, form, caller)) {
        log_error({core::ErrorCode::mismatched_free, record.kind, form, block, record.size, caller,
                   stack_id, record.stack_id, core::invalid_stack_id, 1});
    }
    return {action_for(core::is_aligned(record.kind)), block, true, record};
}

}  // namespace

void init_release_check(HMODULE self_module) {
    self_base = self_module;
    new_layer_export =
        reinterpret_cast<const void*>(GetProcAddress(self_module, "mlt_new_release"));
    // Pages stay untouched until used.
    freed_slots = static_cast<core::FreedBlock*>(
        VirtualAlloc(nullptr, core::freed_slot_count * sizeof(core::FreedBlock),
                     MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
}

ReleaseCheck check_release(void* ptr, core::ReleaseForm form, const CrtHeap& heap,
                           const void* caller) {
    // Only the opt-in layer pays for a stack on every free.
    const std::uint32_t stack_id =
        core::is_operator_delete(form) ? capture_stack(caller) : core::invalid_stack_id;
    core::AllocRecord record{};
    if (untrack_block(ptr, &record)) {
        return finish_tracked(ptr, record, form, caller, stack_id);
    }
    if (is_live_block(ptr, core::is_aligned(form), heap)) {
        return {action_for(core::is_aligned(form)), ptr, false, record};
    }
    void* const cookie_block = find_cookie_block(ptr, form);
    if (cookie_block != nullptr && untrack_block(cookie_block, &record)) {
        return finish_tracked(cookie_block, record, form, caller, stack_id);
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
    if (find_freed(ptr, freed)) {
        error.code = core::ErrorCode::double_free;
        error.size = freed.size;
        error.alloc_stack_id = freed.alloc_stack_id;
        error.free_stack_id = freed.free_stack_id;
    }
    log_error(error);
    return {ReleaseAction::skip, ptr, false, record};
}

void release_block(void* ptr, core::ReleaseForm form, const CrtHeap& heap, const void* caller) {
    const ReleaseCheck check = check_release(ptr, form, heap, caller);
    if (check.action == ReleaseAction::plain_free) {
        heap.free(check.block);
    } else if (check.action == ReleaseAction::aligned_free) {
        heap.aligned_free(check.block);
    }
}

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
