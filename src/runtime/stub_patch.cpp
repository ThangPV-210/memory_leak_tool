#include "runtime/stub_patch.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mlt::runtime {

namespace {

constexpr std::size_t stub_size = 32;
constexpr std::size_t padding_offset = 24;
constexpr std::size_t moved_size = 3;
constexpr std::size_t allocation_step = 0x10000;
// The far jump reads its target through a signed 32-bit offset.
constexpr std::uintptr_t longest_distance = 0x7FFF0000;

// mov r10,rcx; mov eax,N; test byte ptr [7FFE0308h],1; jne; syscall; ret; int 2Eh; ret; nop
constexpr unsigned char known_stub[stub_size] = {
    0x4C, 0x8B, 0xD1, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xF6, 0x04, 0x25, 0x08, 0x03, 0xFE, 0x7F, 0x01,
    0x75, 0x03, 0x0F, 0x05, 0xC3, 0xCD, 0x2E, 0xC3, 0x0F, 0x1F, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00};

bool is_known_stub(const unsigned char* stub) {
    unsigned char code[stub_size];
    std::memcpy(code, stub, sizeof(code));
    // The system call number differs between Windows versions.
    code[4] = 0;
    code[5] = 0;
    return reinterpret_cast<std::uintptr_t>(stub) % sizeof(LONG64) == 0 &&
           std::memcmp(code, known_stub, sizeof(code)) == 0;
}

// Searches downward from the target; the page holds an address, not code.
void* allocate_near(const unsigned char* target) {
    const auto start = reinterpret_cast<std::uintptr_t>(target);
    std::uintptr_t address = start;
    MEMORY_BASIC_INFORMATION region{};
    while (start - address < longest_distance &&
           VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof(region)) != 0) {
        const auto base = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
        if (region.State == MEM_FREE && region.RegionSize >= allocation_step) {
            const std::uintptr_t candidate =
                (base + region.RegionSize - allocation_step) & ~(allocation_step - 1);
            if (candidate >= base && start - candidate < longest_distance) {
                void* const page = VirtualAlloc(reinterpret_cast<void*>(candidate), sizeof(void*),
                                                MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
                if (page != nullptr) {
                    return page;
                }
            }
        }
        address = base - 1;
    }
    return nullptr;
}

// One aligned store, so another thread runs either the old code or the new, never a mix.
void store_code(unsigned char* target, const unsigned char (&code)[sizeof(LONG64)]) {
    LONG64 value = 0;
    std::memcpy(&value, code, sizeof(value));
    InterlockedExchange64(reinterpret_cast<volatile LONG64*>(target), value);
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(code));
}

PatchState patch(unsigned char* stub, void* relay_address) {
    // Another tool may have changed the code since the start.
    if (!is_known_stub(stub)) {
        return PatchState::unknown_code;
    }
    DWORD old_protect = 0;
    // Keeps execute for other threads; fails when the process forbids dynamic code.
    if (!VirtualProtect(stub, stub_size, PAGE_EXECUTE_READWRITE | PAGE_TARGETS_NO_UPDATE,
                        &old_protect)) {
        return PatchState::blocked;
    }
    // jmp [relay_address], in the padding that never runs.
    unsigned char far_jump[sizeof(LONG64)] = {0xFF, 0x25, 0, 0, 0, 0, 0xCC, 0xCC};
    constexpr std::size_t far_jump_size = 6;
    const auto distance = static_cast<std::int32_t>(static_cast<unsigned char*>(relay_address) -
                                                    (stub + padding_offset + far_jump_size));
    std::memcpy(far_jump + 2, &distance, sizeof(distance));
    store_code(stub + padding_offset, far_jump);
    // Bytes 3 to 7 stay, so a thread between the first two old instructions runs on unharmed.
    unsigned char short_jump[sizeof(LONG64)];
    std::memcpy(short_jump, stub, sizeof(short_jump));
    short_jump[0] = 0xEB;
    short_jump[1] = padding_offset - 2;
    store_code(stub, short_jump);
    VirtualProtect(stub, stub_size, old_protect | PAGE_TARGETS_NO_UPDATE, &old_protect);
    return PatchState::set;
}

}  // namespace

void StubPatch::prepare(unsigned char* stub, const void* relay) {
    if (stub == nullptr || !is_known_stub(stub)) {
        state_ = PatchState::unknown_code;
        return;
    }
    relay_address_ = allocate_near(stub);
    if (relay_address_ != nullptr) {
        std::memcpy(relay_address_, &relay, sizeof(relay));
        stub_ = stub;
    }
}

PatchState StubPatch::apply() {
    AcquireSRWLockExclusive(&lock_);
    if (!tried_) {
        tried_ = true;
        if (stub_ != nullptr) {
            state_ = patch(stub_, relay_address_);
        }
    }
    const PatchState state = state_;
    ReleaseSRWLockExclusive(&lock_);
    return state;
}

const void* stub_body(const unsigned char* stub) { return stub + moved_size; }

}  // namespace mlt::runtime
