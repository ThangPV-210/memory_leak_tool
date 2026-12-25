#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <string>

// Usage: MLT_WATCH PROGRAM. Ends mlt_watch while the program runs; the program must not notice.
int main(int argc, char** argv) {
    if (argc < 3) {
        return 1;
    }
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    CreatePipe(&read_end, &write_end, &inheritable, 0);
    SetHandleInformation(read_end, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = write_end;
    startup.hStdError = write_end;
    PROCESS_INFORMATION watch{};
    std::string command =
        '"' + std::string(argv[1]) + "\" --interval-ms 100 \"" + argv[2] + "\" grow 1500";
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                        &startup, &watch)) {
        std::puts("KILLER FAIL: cannot start mlt_watch");
        return 1;
    }
    CloseHandle(write_end);
    // The pipe breaks once the program, its last writer, has ended.
    std::string output;
    char buffer[4096];
    DWORD received = 0;
    bool was_killed = false;
    std::size_t length_at_kill = 0;
    while (ReadFile(read_end, buffer, sizeof(buffer), &received, nullptr) && received != 0) {
        output.append(buffer, received);
        if (!was_killed && output.find("scan 2 of the 5") != std::string::npos) {
            was_killed = TerminateProcess(watch.hProcess, 1) != FALSE;
            length_at_kill = output.size();
        }
    }
    std::printf("%s\n", output.c_str());
    const std::string rest = output.substr(length_at_kill);
    const bool is_whole = rest.find("SCENARIO OK") != std::string::npos &&
                          rest.find("==== mlt: 1 leak groups, ") != std::string::npos &&
                          rest.find("\nSummary: ") != std::string::npos;
    std::puts(was_killed && is_whole ? "KILLER OK" : "KILLER FAIL: the program did not end well");
    return 0;
}
