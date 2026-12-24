#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mlt::runtime {

// Remembers without a lock how far each return address is from the next one on the stack. An entry
// counts only in its own generation, so forgetting all of them takes the same time at any capacity.
class FrameSizeCache {
public:
    static constexpr unsigned address_bits = 48;
    static constexpr std::size_t capacity = std::size_t{1} << 16;
    // Steps count stack slots and are never zero.
    static constexpr std::uint64_t max_step = 0xffff;
    static constexpr std::uint64_t not_cached = 0;

    // Read it before looking at any code; an entry stored after a change is then void.
    std::uint64_t generation() const {
        return (generation_.load(std::memory_order_acquire) & 0xffffULL) << step_bits;
    }

    std::uint64_t find(std::uint64_t address, std::uint64_t generation) const {
        const std::uint64_t hash = hash_of(address);
        const std::uint64_t key = key_of(hash, generation);
        const std::uint64_t entry = entries_[index_of(hash)].load(std::memory_order_relaxed);
        return (entry ^ key) <= max_step ? entry & max_step : not_cached;
    }

    void store(std::uint64_t address, std::uint64_t generation, std::uint64_t step) {
        const std::uint64_t hash = hash_of(address);
        entries_[index_of(hash)].store(key_of(hash, generation) | step, std::memory_order_relaxed);
    }

    void forget_all() {
        const std::uint32_t next = generation_.fetch_add(1) + 1;
        // Entries keep 16 bits of the generation. Two sweeps half a cycle apart empty every entry
        // before its number comes back, unless its store takes more than 32,000 changes.
        entries_[next % capacity].store(0, std::memory_order_relaxed);
        entries_[(next + capacity / 2) % capacity].store(0, std::memory_order_relaxed);
    }

private:
    static constexpr unsigned step_bits = 16;

    // Fibonacci hashing into the high 48 bits. An odd factor maps no two addresses to one hash, so
    // the index and the 32 bits kept in the entry identify the address.
    static std::uint64_t hash_of(std::uint64_t address) {
        return address * (0x9e3779b97f4bULL << (64 - address_bits));
    }
    static std::size_t index_of(std::uint64_t hash) { return hash >> 48; }
    static std::uint64_t key_of(std::uint64_t hash, std::uint64_t generation) {
        return hash << 16 | generation;
    }

    // Hash, generation and step share one word, so readers never see half an entry.
    std::atomic<std::uint64_t> entries_[capacity] = {};
    std::atomic<std::uint32_t> generation_{0};
};

}  // namespace mlt::runtime
