#include "watched_program.h"

#include <algorithm>
#include <cstring>
#include <random>

namespace mlt::watch {

namespace {

constexpr DWORD pipe_buffer_size = 64 * 1024;
constexpr std::size_t read_chunk_size = 64 * 1024;

std::wstring random_pipe_name() {
    std::random_device random;
    wchar_t name[64];
    swprintf_s(name, L"mlt_watch_%lu_%08x%08x", GetCurrentProcessId(), random(), random());
    return name;
}

DWORD remaining_ms(ULONGLONG deadline) {
    const ULONGLONG now = GetTickCount64();
    return now >= deadline ? 0 : static_cast<DWORD>(deadline - now);
}

}  // namespace

bool WatchedProgram::create_pipe(std::wstring& name) {
    name = random_pipe_name();
    connect_event_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    read_event_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    pipe_.reset(CreateNamedPipeW(
        (core::watch_pipe_prefix + name).c_str(),
        PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0,
        pipe_buffer_size, 0, nullptr));
    if (connect_event_.get() == nullptr || read_event_.get() == nullptr ||
        pipe_.get() == INVALID_HANDLE_VALUE) {
        return false;
    }
    listen();
    return true;
}

void WatchedProgram::listen() {
    connect_state_ = {};
    connect_state_.hEvent = connect_event_.get();
    if (!ConnectNamedPipe(pipe_.get(), &connect_state_) && GetLastError() != ERROR_IO_PENDING) {
        // A client was faster.
        SetEvent(connect_event_.get());
    }
}

DWORD WatchedProgram::start(std::wstring command_line, std::uint64_t scan_interval_ms) {
    std::wstring name;
    if (!create_pipe(name)) {
        return GetLastError();
    }
    // The program inherits these.
    SetEnvironmentVariableW(core::watch_pipe_variable, name.c_str());
    SetEnvironmentVariableW(core::watch_interval_variable,
                            std::to_wstring(scan_interval_ms).c_str());
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    const BOOL started = CreateProcessW(nullptr, command_line.data(), nullptr, nullptr, TRUE, 0,
                                        nullptr, nullptr, &startup, &process);
    const DWORD error = started ? 0 : GetLastError();
    SetEnvironmentVariableW(core::watch_pipe_variable, nullptr);
    SetEnvironmentVariableW(core::watch_interval_variable, nullptr);
    if (started) {
        CloseHandle(process.hThread);
        process_.reset(process.hProcess);
        process_id_ = process.dwProcessId;
    }
    return error;
}

DWORD WatchedProgram::exit_code() const {
    WaitForSingleObject(process_.get(), INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(process_.get(), &code);
    return code;
}

ReadStatus WatchedProgram::wait_for_connection(ULONGLONG deadline) {
    while (true) {
        const HANDLE handles[] = {connect_event_.get(), process_.get()};
        const DWORD signaled = WaitForMultipleObjects(2, handles, FALSE, remaining_ms(deadline));
        if (signaled == WAIT_TIMEOUT) {
            return ReadStatus::timed_out;
        }
        if (signaled != WAIT_OBJECT_0) {
            return ReadStatus::closed;
        }
        ULONG client_id = 0;
        if (GetNamedPipeClientProcessId(pipe_.get(), &client_id) && client_id == process_id_) {
            is_connected_ = true;
            return ReadStatus::frame;
        }
        // A child of a program without mlt; its scans are not those of the program.
        DisconnectNamedPipe(pipe_.get());
        listen();
    }
}

ReadStatus WatchedProgram::read_some(std::size_t count, ULONGLONG deadline) {
    const std::size_t old_size = partial_.size();
    partial_.resize(old_size + count);
    OVERLAPPED overlapped{};
    overlapped.hEvent = read_event_.get();
    ReadStatus status = ReadStatus::frame;
    DWORD received = 0;
    if (!ReadFile(pipe_.get(), partial_.data() + old_size, static_cast<DWORD>(count), nullptr,
                  &overlapped) &&
        GetLastError() != ERROR_IO_PENDING) {
        status = ReadStatus::closed;
    } else {
        if (WaitForSingleObject(read_event_.get(), remaining_ms(deadline)) == WAIT_TIMEOUT) {
            CancelIoEx(pipe_.get(), &overlapped);
        }
        if (!GetOverlappedResult(pipe_.get(), &overlapped, &received, TRUE)) {
            status = GetLastError() == ERROR_OPERATION_ABORTED ? ReadStatus::timed_out
                                                               : ReadStatus::closed;
        }
    }
    partial_.resize(old_size + received);
    return status;
}

ReadStatus WatchedProgram::read_frame(Frame& frame, DWORD timeout_ms) {
    const ULONGLONG deadline = GetTickCount64() + timeout_ms;
    ReadStatus status = is_connected_ ? ReadStatus::frame : wait_for_connection(deadline);
    // After a timeout, the next call goes on in the middle of the frame.
    while (status == ReadStatus::frame) {
        core::WatchFrameHeader header{};
        std::size_t wanted_size = sizeof(header);
        if (partial_.size() >= sizeof(header)) {
            std::memcpy(&header, partial_.data(), sizeof(header));
            if (header.payload_size > core::max_watch_payload_size) {
                return ReadStatus::invalid;
            }
            wanted_size += header.payload_size;
            if (partial_.size() == wanted_size) {
                frame.kind = header.kind;
                frame.payload.assign(partial_, sizeof(header));
                partial_.clear();
                return ReadStatus::frame;
            }
        }
        status = read_some(std::min(wanted_size - partial_.size(), read_chunk_size), deadline);
    }
    return status;
}

}  // namespace mlt::watch
