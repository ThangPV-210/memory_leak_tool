#include "runtime/registry.h"

#include <windows.h>

#include <atomic>
#include <new>

#include "core/hash.h"
#include "runtime/shutdown_lock.h"

namespace mlt::runtime {

namespace {

constexpr unsigned shard_bits = 4;
constexpr std::size_t shard_count = std::size_t{1} << shard_bits;

struct Shard {
    SRWLOCK lock = SRWLOCK_INIT;
    core::PtrTable table{heap_allocator()};
};

using ShutdownInProgressFn = BOOLEAN(NTAPI*)();

HANDLE private_heap = nullptr;
ShutdownInProgressFn shutdown_in_progress = nullptr;
// Set at shutdown once a killed thread is found to hold an mlt lock.
std::atomic<bool> lock_orphaned{false};
Shard* shards = nullptr;
core::Stats block_stats;
std::atomic<std::uint64_t> last_seq{0};
thread_local bool inside_mlt = false;

void* heap_allocate(std::size_t bytes, void*) { return HeapAlloc(private_heap, 0, bytes); }

void heap_deallocate(void* ptr, void*) { HeapFree(private_heap, 0, ptr); }

// High hash bits pick the shard; PtrTable uses the low bits for the slot.
Shard& shard_of(const void* ptr) {
    const std::uint64_t hash = core::mix64(reinterpret_cast<std::uintptr_t>(ptr));
    return shards[hash >> (64 - shard_bits)];
}

}  // namespace

bool init_registry() {
    private_heap = HeapCreate(0, 0, 0);
    if (private_heap == nullptr) {
        return false;
    }
    shutdown_in_progress = reinterpret_cast<ShutdownInProgressFn>(
        GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlDllShutdownInProgress"));
    void* storage = HeapAlloc(private_heap, 0, sizeof(Shard) * shard_count);
    if (storage == nullptr) {
        return false;
    }
    // Never destroyed: hooks may still run after DLL_PROCESS_DETACH.
    shards = static_cast<Shard*>(storage);
    for (std::size_t index = 0; index < shard_count; ++index) {
        new (&shards[index]) Shard();
    }
    return true;
}

bool process_is_exiting() { return shutdown_in_progress != nullptr && shutdown_in_progress(); }

bool acquire_lock(SRWLOCK& lock) {
    if (lock_orphaned) {
        return false;
    }
    if (TryAcquireSRWLockExclusive(&lock)) {
        return true;
    }
    // Waiting here at shutdown would make ntdll end the process on the spot.
    if (process_is_exiting()) {
        lock_orphaned = true;
        return false;
    }
    AcquireSRWLockExclusive(&lock);
    return true;
}

core::RawAllocator heap_allocator() { return {&heap_allocate, &heap_deallocate, nullptr}; }

ReentryGuard::ReentryGuard() : entered_(!inside_mlt) { inside_mlt = true; }

ReentryGuard::~ReentryGuard() {
    if (entered_) {
        inside_mlt = false;
    }
}

bool release_reentry_guard() {
    const bool was_inside = inside_mlt;
    inside_mlt = false;
    return was_inside;
}

bool track_block(const void* ptr, std::size_t size, std::uint32_t stack_id) {
    const core::AllocRecord record{size, last_seq.fetch_add(1, std::memory_order_relaxed) + 1,
                                   stack_id};
    Shard& shard = shard_of(ptr);
    if (!acquire_lock(shard.lock)) {
        return false;
    }
    // A stale entry means the old block was freed behind our back.
    const core::AllocRecord* stale = shard.table.find(ptr);
    const bool replaced = stale != nullptr;
    const std::size_t stale_size = replaced ? stale->size : 0;
    const bool inserted = shard.table.insert(ptr, record);
    ReleaseSRWLockExclusive(&shard.lock);
    if (replaced) {
        block_stats.on_free(stale_size);
    }
    if (inserted) {
        block_stats.on_alloc(size);
    }
    return inserted;
}

bool untrack_block(const void* ptr, core::AllocRecord* removed) {
    core::AllocRecord record{};
    Shard& shard = shard_of(ptr);
    if (!acquire_lock(shard.lock)) {
        return false;
    }
    const bool erased = shard.table.erase(ptr, &record);
    ReleaseSRWLockExclusive(&shard.lock);
    if (!erased) {
        return false;
    }
    // Size comes from the erased record, so live bytes never underflow.
    block_stats.on_free(record.size);
    if (removed != nullptr) {
        *removed = record;
    }
    return true;
}

void for_each_block(BlockVisitor visit, void* context) {
    for (std::size_t index = 0; index < shard_count; ++index) {
        Shard& shard = shards[index];
        AcquireSRWLockShared(&shard.lock);
        shard.table.for_each(
            [&](const void* ptr, const core::AllocRecord& record) { visit(ptr, record, context); });
        ReleaseSRWLockShared(&shard.lock);
    }
}

bool reclaim_registry_locks() {
    for (std::size_t index = 0; index < shard_count; ++index) {
        if (!reclaim_lock(shards[index].lock)) {
            return false;
        }
    }
    return true;
}

core::StatsSnapshot stats_snapshot() { return block_stats.snapshot(); }

}  // namespace mlt::runtime
