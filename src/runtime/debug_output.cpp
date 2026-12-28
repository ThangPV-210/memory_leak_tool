#include "runtime/debug_output.h"

#include <algorithm>

namespace mlt::runtime {

namespace {

constexpr DWORD longest_wait_ms = 100;

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE handle) : handle_(handle) {}
    ~ScopedHandle() {
        if (handle_ != nullptr) {
            CloseHandle(handle_);
        }
    }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    HANDLE get() const { return handle_; }

private:
    HANDLE handle_;
};

bool has_listener() {
    const ScopedHandle buffer(OpenFileMappingW(FILE_MAP_READ, FALSE, L"DBWIN_BUFFER"));
    return buffer.get() != nullptr || GetLastError() != ERROR_FILE_NOT_FOUND;
}

}  // namespace

bool DebugOutput::wait_for(HANDLE handle) {
    const ULONGLONG start = GetTickCount64();
    const DWORD result =
        WaitForSingleObject(handle, (std::min)(longest_wait_ms, remaining_wait_ms_));
    const ULONGLONG waited_ms = GetTickCount64() - start;
    remaining_wait_ms_ -= static_cast<DWORD>((std::min<ULONGLONG>)(waited_ms, remaining_wait_ms_));
    // A mutex whose owner died is owned now, too.
    return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}

// The caller owns the mutex, so no other program can take the listener's signal.
bool DebugOutput::send_in_turn(const char* line) {
    if (has_listener()) {
        const ScopedHandle ready(
            OpenEventW(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, L"DBWIN_BUFFER_READY"));
        if (ready.get() != nullptr) {
            if (!wait_for(ready.get())) {
                return false;
            }
            // The wait took the signal that OutputDebugString waits for.
            SetEvent(ready.get());
        }
    }
    OutputDebugStringA(line);
    return true;
}

void DebugOutput::send(const char* line) {
    if (IsDebuggerPresent()) {
        OutputDebugStringA(line);
        return;
    }
    if (has_given_up_) {
        return;
    }
    // OutputDebugString takes the same mutex again, which its owner may do.
    const ScopedHandle mutex(OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"DBWinMutex"));
    bool is_sent = false;
    if (mutex.get() == nullptr) {
        // The first call in a session creates the mutex.
        is_sent = GetLastError() == ERROR_FILE_NOT_FOUND && send_in_turn(line);
    } else if (wait_for(mutex.get())) {
        is_sent = send_in_turn(line);
        ReleaseMutex(mutex.get());
    }
    if (!is_sent) {
        has_given_up_ = true;
        has_lost_lines_ = has_listener();
    }
}

}  // namespace mlt::runtime
