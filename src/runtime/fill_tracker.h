#pragma once

#include <atomic>
#include <cstdint>

namespace mlt::runtime {

// Tells whether a lock-free cache may hold entries. One word counts running and finished fills,
// so a fill that is still writing always counts, however many clears it overlaps.
class FillTracker {
public:
    void begin_fill() { fills_.fetch_add(running_fill); }
    void end_fill() { fills_.fetch_sub(running_fill - 1); }

    // Forgets the finished fills; running ones stay, because they may write after the clear.
    bool take_needs_clear() { return fills_.fetch_and(~(running_fill - 1)) != 0; }

private:
    // Finished fills use the low 48 bits, running ones the bits above.
    static constexpr std::uint64_t running_fill = std::uint64_t{1} << 48;

    std::atomic<std::uint64_t> fills_{0};
};

}  // namespace mlt::runtime
