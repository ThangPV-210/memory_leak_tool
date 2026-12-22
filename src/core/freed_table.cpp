#include "core/freed_table.h"

#include "core/hash.h"

namespace mlt::core {

std::size_t FreedTable::slot_of(const void* ptr) {
    return static_cast<std::size_t>(mix64(reinterpret_cast<std::uintptr_t>(ptr))) &
           (freed_slot_count - 1);
}

void FreedTable::remember(const void* ptr, const AllocRecord& record, std::uint32_t free_stack_id) {
    slots_[slot_of(ptr)] = {ptr, record.size, record.stack_id, free_stack_id};
}

bool FreedTable::find(const void* ptr, FreedBlock& found) const {
    const FreedBlock& slot = slots_[slot_of(ptr)];
    if (ptr == nullptr || slot.ptr != ptr) {
        return false;
    }
    found = slot;
    return true;
}

}  // namespace mlt::core
