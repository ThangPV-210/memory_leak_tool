#pragma once

#include <windows.h>

namespace mlt::runtime {

// Sends lines to the debugger or to a listener such as DebugView. Without a debugger,
// OutputDebugString can wait 10 seconds per line for other programs, so this waits first, and less.
class DebugOutput {
public:
    static constexpr DWORD longest_total_wait_ms = 500;

    explicit DebugOutput(DWORD total_wait_ms = longest_total_wait_ms)
        : remaining_wait_ms_(total_wait_ms) {}

    // Drops the line once a wait has run out.
    void send(const char* line);

    // True when a listener missed lines.
    bool has_lost_lines() const { return has_lost_lines_; }

private:
    bool wait_for(HANDLE handle);
    bool send_in_turn(const char* line);

    DWORD remaining_wait_ms_;
    bool has_given_up_ = false;
    bool has_lost_lines_ = false;
};

}  // namespace mlt::runtime
