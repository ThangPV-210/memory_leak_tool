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

    // Read it before looking at any code; an entry stored after a change is then void.
    std::uint64_t generation() const {
        return std::uint64_t{generation_.load(std::memory_order_acquire)} << 48;
    }

    // The same with all its bits, for a caller whose entries no sweep clears.
    std::uint32_t change_count() const { return generation_.load(std::memory_order_acquire); }

    // One comparison rejects another address, another generation and an empty entry.
    bool find(std::uint64_t address, std::uint64_t generation, std::uint64_t& step) const {
        const std::uint64_t hash = hash_of(address);
        const std::uint64_t entry = entries_[index_of(hash)].load(std::memory_order_relaxed);
        step = entry & max_step;
        return (entry ^ hash ^ generation) - 1 < max_step;
    }

    void store(std::uint64_t address, std::uint64_t generation, std::uint64_t step) {
        const std::uint64_t hash = hash_of(address);
        entries_[index_of(hash)].store(hash ^ generation ^ step, std::memory_order_relaxed);
    }

    void forget_all() {
        const std::uint32_t next = generation_.fetch_add(1) + 1;
        // Entries keep 16 bits of the generation. Two sweeps half a cycle apart empty every entry
        // before its number comes back, unless its store takes more than 32,000 changes.
        entries_[next % capacity].store(0, std::memory_order_relaxed);
        entries_[(next + capacity / 2) % capacity].store(0, std::memory_order_relaxed);
    }

private:
    // Fibonacci hashing into the high 48 bits. An odd factor maps no two addresses to one hash.
    static std::uint64_t hash_of(std::uint64_t address) {
        return address * (0x9e3779b97f4bULL << (64 - address_bits));
    }
    static std::size_t index_of(std::uint64_t hash) { return hash >> 48; }

    // The hash, its high 16 bits mixed with the generation, and the step below it. All in one word,
    // so readers never see half an entry.
    std::atomic<std::uint64_t> entries_[capacity] = {};
    std::atomic<std::uint32_t> generation_{0};
};

}  // namespace mlt::runtime
