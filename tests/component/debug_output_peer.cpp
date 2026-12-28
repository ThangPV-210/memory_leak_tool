#include <windows.h>

#include <sddl.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

// Runs a program while this one owns the mutex of OutputDebugString or listens as DebugView does,
// then checks what the program printed and sent.
namespace {

// Other programs of the user wait for the mutex too, so it is never held longer.
constexpr DWORD longest_hold_ms = 2000;
constexpr DWORD longest_start_ms = 10000;
constexpr DWORD slow_read_ms = 20;
// A busy PC can make a correct program miss the time limit, but a blocked one always misses it.
constexpr int max_attempts = 3;
// CMake knows it as SKIP_RETURN_CODE.
constexpr int skipped_exit_code = 77;
constexpr const char* lost_lines_notice = "[mlt] a program that reads debug output did not respond";

struct Mode {
    const char* name;
    bool holds_mutex;
    bool has_listener;
    bool reads_lines;
    DWORD read_delay_ms;
    bool restricts_event;
    bool abandons_mutex;
    bool expects_notice;
    // False for a program that knows nothing of the two events.
    bool is_synchronized;
};

constexpr Mode modes[] = {
    {"held", true, false, false, 0, false, false, false, true},
    {"held_at_start", true, false, false, 0, false, false, false, false},
    {"held_with_listener", true, true, true, 0, false, false, true, true},
    {"quiet", false, false, false, 0, false, false, false, true},
    {"listener", false, true, true, 0, false, false, false, true},
    {"slow_listener", false, true, true, slow_read_ms, false, false, false, true},
    {"strict_listener", false, true, true, 0, true, false, false, true},
    {"deaf_listener", false, true, false, 0, false, false, true, true},
    {"abandoned", false, true, true, 0, false, true, false, true},
};

bool attempt_failed = false;

void check(bool passed, const char* what) {
    if (!passed) {
        std::printf("not met: %s\n", what);
        attempt_failed = true;
    }
}

// Only OutputDebugString creates the mutex with the access rights that every program needs.
HANDLE open_mutex() {
    OutputDebugStringA("");
    return OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"DBWinMutex");
}

bool take(HANDLE mutex) {
    const DWORD result = WaitForSingleObject(mutex, longest_hold_ms);
    return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}

// Null unless another program already uses the debug output of Windows.
const char* find_foreign_use() {
    const HANDLE buffer = OpenFileMappingW(FILE_MAP_READ, FALSE, L"DBWIN_BUFFER");
    if (buffer != nullptr || GetLastError() == ERROR_ACCESS_DENIED) {
        return "another program listens for debug output (DBWIN_BUFFER exists)";
    }
    // Not open_mutex: OutputDebugString would wait for the owner without a limit.
    const HANDLE mutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, L"DBWinMutex");
    if (mutex == nullptr) {
        return nullptr;
    }
    const bool is_free = take(mutex);
    if (is_free) {
        ReleaseMutex(mutex);
    }
    CloseHandle(mutex);
    return is_free ? nullptr : "another program holds DBWinMutex";
}

class Listener {
public:
    explicit Listener(const Mode& mode) : mode_(mode) {
        buffer_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, size,
                                     L"DBWIN_BUFFER");
        check(buffer_ != nullptr && GetLastError() != ERROR_ALREADY_EXISTS,
              "no other program listens for debug output");
        view_ = static_cast<const Message*>(MapViewOfFile(buffer_, FILE_MAP_READ, 0, 0, 0));
        SECURITY_ATTRIBUTES wait_only{sizeof(wait_only), nullptr, FALSE};
        ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;0x00100000;;;WD)", SDDL_REVISION_1, &wait_only.lpSecurityDescriptor, nullptr);
        ready_ = CreateEventW(mode.restricts_event ? &wait_only : nullptr, FALSE, mode.reads_lines,
                              L"DBWIN_BUFFER_READY");
        LocalFree(wait_only.lpSecurityDescriptor);
        written_ = CreateEventW(nullptr, FALSE, FALSE, L"DBWIN_DATA_READY");
        if (mode.reads_lines) {
            reader_ = std::thread([this] { read(); });
        }
    }

    // Returns what the process sent.
    std::string stop(DWORD process_id) {
        process_id_ = process_id;
        is_stopping_ = true;
        if (reader_.joinable()) {
            reader_.join();
        }
        // Frees any program that still waits for a listener that does not read.
        SetEvent(ready_);
        UnmapViewOfFile(view_);
        CloseHandle(buffer_);
        CloseHandle(ready_);
        CloseHandle(written_);
        return text_;
    }

    void follow(DWORD process_id) { process_id_ = process_id; }

private:
    static constexpr DWORD size = 4096;
    struct Message {
        DWORD process_id;
        char text[size - sizeof(DWORD)];
    };

    void read() {
        constexpr DWORD poll_ms = 50;
        for (;;) {
            if (WaitForSingleObject(written_, poll_ms) != WAIT_OBJECT_0) {
                if (is_stopping_) {
                    return;
                }
                continue;
            }
            if (view_->process_id == process_id_) {
                Sleep(mode_.read_delay_ms);
                text_ += view_->text;
            }
            SetEvent(ready_);
        }
    }

    const Mode& mode_;
    HANDLE buffer_ = nullptr;
    HANDLE ready_ = nullptr;
    HANDLE written_ = nullptr;
    const Message* view_ = nullptr;
    std::atomic<DWORD> process_id_{0};
    std::atomic<bool> is_stopping_{false};
    std::string text_;
    std::thread reader_;
};

// Collects both output streams of a program; ends it together with its children.
class Program {
public:
    explicit Program(std::string command) {
        SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
        HANDLE write_end = nullptr;
        CreatePipe(&read_end_, &write_end, &inheritable, 0);
        SetHandleInformation(read_end_, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = write_end;
        startup.hStdError = write_end;
        job_ = CreateJobObjectW(nullptr, nullptr);
        const bool is_started =
            CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED,
                           nullptr, nullptr, &startup, &process_) != 0;
        CloseHandle(write_end);
        check(is_started, "the program starts");
        if (is_started) {
            AssignProcessToJobObject(job_, process_.hProcess);
            ResumeThread(process_.hThread);
        }
        reader_ = std::thread([this] { read(); });
    }

    HANDLE handle() const { return process_.hProcess; }
    DWORD id() const { return process_.dwProcessId; }

    // Returns the exit code.
    DWORD finish() {
        TerminateJobObject(job_, 1);
        reader_.join();
        DWORD exit_code = 1;
        GetExitCodeProcess(process_.hProcess, &exit_code);
        CloseHandle(process_.hProcess);
        CloseHandle(process_.hThread);
        CloseHandle(job_);
        CloseHandle(read_end_);
        return exit_code;
    }

    const std::string& text() const { return text_; }

private:
    void read() {
        char part[4096];
        DWORD length = 0;
        while (ReadFile(read_end_, part, sizeof(part), &length, nullptr) && length != 0) {
            text_.append(part, length);
        }
    }

    HANDLE read_end_ = nullptr;
    HANDLE job_ = nullptr;
    PROCESS_INFORMATION process_{};
    std::string text_;
    std::thread reader_;
};

// The mutex stays behind without an owner, unless another program takes it first.
void abandon_mutex(const std::string& own_path, const std::string& ready_name, HANDLE ready) {
    Program holder('"' + own_path + "\" hold " + ready_name);
    check(WaitForSingleObject(ready, longest_start_ms) == WAIT_OBJECT_0, "the holder starts");
    holder.finish();
    ResetEvent(ready);
}

int hold_until_killed(const char* ready_name) {
    const HANDLE mutex = open_mutex();
    if (!take(mutex)) {
        return 1;
    }
    SetEvent(OpenEventA(EVENT_MODIFY_STATE, FALSE, ready_name));
    Sleep(longest_hold_ms);
    ReleaseMutex(mutex);
    return 0;
}

std::size_t count(const std::string& text, const char* part) {
    std::size_t found = 0;
    for (std::size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + 1)) {
        ++found;
    }
    return found;
}

void check_sent_text(const std::string& sent, const std::string& printed) {
    check(sent.rfind("[mlt] active: ", 0) == 0 && count(sent, "\nSummary: ") == 1,
          "the listener gets the whole report");
    check(printed.size() >= sent.size() &&
              printed.compare(printed.size() - sent.size(), sent.size(), sent) == 0,
          "the listener gets the printed lines");
}

void run(const Mode& mode, const std::string& own_path, const std::string& command, int attempt) {
    const std::string suffix =
        std::to_string(GetCurrentProcessId()) + '_' + std::to_string(attempt);
    const std::string ready_name = "mlt_test_ready_" + suffix;
    const std::string go_name = "mlt_test_go_" + suffix;
    const HANDLE ready = CreateEventA(nullptr, TRUE, FALSE, ready_name.c_str());
    const HANDLE go = CreateEventA(nullptr, TRUE, FALSE, go_name.c_str());
    const HANDLE mutex = open_mutex();
    check(mutex != nullptr, "the mutex opens");

    if (!mode.is_synchronized) {
        check(take(mutex), "this program gets the mutex");
    }
    Program program(mode.is_synchronized ? command + ' ' + ready_name + ' ' + go_name : command);
    if (mode.is_synchronized) {
        check(WaitForSingleObject(ready, longest_start_ms) == WAIT_OBJECT_0,
              "the program is ready");
    }
    std::string sent;
    {
        Listener* const listener = mode.has_listener ? new Listener(mode) : nullptr;
        if (listener != nullptr) {
            listener->follow(program.id());
        }
        if (mode.abandons_mutex) {
            abandon_mutex(own_path, ready_name, ready);
        }
        if (mode.holds_mutex && mode.is_synchronized) {
            check(take(mutex), "this program gets the mutex");
        }
        SetEvent(go);
        check(WaitForSingleObject(program.handle(), longest_hold_ms) == WAIT_OBJECT_0,
              "the program exits in time");
        if (mode.holds_mutex) {
            ReleaseMutex(mutex);
        }
        check(program.finish() == 0, "exit code 0");
        if (listener != nullptr) {
            sent = listener->stop(program.id());
            delete listener;
        }
    }
    const std::string& printed = program.text();
    std::printf("%s", printed.c_str());
    check(count(printed, "\nSummary: ") == 1, "one whole report");
    check(count(printed, lost_lines_notice) == (mode.expects_notice ? 1u : 0u),
          "a notice only when a listener misses lines");
    if (mode.reads_lines && !mode.expects_notice) {
        check_sent_text(sent, printed);
    }
    CloseHandle(mutex);
    CloseHandle(go);
    CloseHandle(ready);
}

}  // namespace

// Usage: debug_output_peer <mode> <program> [<argument>...]
int main(int argument_count, char** arguments) {
    if (argument_count < 3) {
        return 1;
    }
    if (std::strcmp(arguments[1], "hold") == 0) {
        return hold_until_killed(arguments[2]);
    }
    std::string command;
    for (int index = 2; index < argument_count; ++index) {
        command += (index == 2 ? "\"" : " \"") + std::string(arguments[index]) + '"';
    }
    for (const Mode& mode : modes) {
        if (std::strcmp(arguments[1], mode.name) != 0) {
            continue;
        }
        // Only before the first attempt, so that no failure of the program is skipped.
        if (const char* const foreign_use = find_foreign_use()) {
            std::printf("SKIPPED: %s\n", foreign_use);
            return skipped_exit_code;
        }
        for (int attempt = 0; attempt < max_attempts; ++attempt) {
            attempt_failed = false;
            run(mode, arguments[0], command, attempt);
            if (!attempt_failed) {
                return 0;
            }
        }
        return 1;
    }
    std::printf("unknown mode %s\n", arguments[1]);
    return 1;
}
