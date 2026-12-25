#pragma once

#define NOMINMAX
#include <windows.h>

#include <cstdint>
#include <string>

#include "core/watch_protocol.h"

namespace mlt::watch {

struct Frame {
    core::WatchFrameKind kind;
    std::string payload;
};

enum class ReadStatus {
    frame,
    timed_out,
    // The program ended or closed its end of the pipe.
    closed,
    // What came is no frame.
    invalid,
};

class UniqueHandle {
public:
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : handle_(handle) {}
    ~UniqueHandle() { reset(); }
    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    HANDLE get() const { return handle_; }
    void reset(HANDLE handle = nullptr) {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = handle;
    }

private:
    HANDLE handle_ = nullptr;
};

// A program started with the pipe that its mlt.dll sends frames to.
class WatchedProgram {
public:
    // Returns 0 or the Windows error.
    DWORD start(std::wstring command_line, std::uint64_t scan_interval_ms);
    ReadStatus read_frame(Frame& frame, DWORD timeout_ms);
    // True once mlt.dll in the program itself has opened the pipe.
    bool is_connected() const { return is_connected_; }
    // The program goes on without the pipe.
    void disconnect() { pipe_.reset(); }

    HANDLE process() const { return process_.get(); }
    // Waits for the program to end.
    DWORD exit_code() const;

private:
    // Also starts to wait for the program, so even one that ends at once is seen.
    bool create_pipe(std::wstring& name);
    void listen();
    // The status is frame once the program itself is connected.
    ReadStatus wait_for_connection(ULONGLONG deadline);
    // Adds at most count bytes to partial_.
    ReadStatus read_some(std::size_t count, ULONGLONG deadline);

    UniqueHandle connect_event_;
    UniqueHandle read_event_;
    // Windows writes to it until the connection is made, so it must outlive the pipe.
    OVERLAPPED connect_state_{};
    UniqueHandle pipe_;
    UniqueHandle process_;
    DWORD process_id_ = 0;
    bool is_connected_ = false;
    // What has come of the frame that is being read, header included.
    std::string partial_;
};

}  // namespace mlt::watch
