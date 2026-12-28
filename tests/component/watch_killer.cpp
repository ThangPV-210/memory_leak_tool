#define NOMINMAX
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <string>

// Usage: kill|interrupt MLT_WATCH PROGRAM. While the program runs, it kills mlt_watch, which the
// program must not notice, or presses Ctrl+C, after which mlt_watch must print its summary.
namespace {

constexpr const char* own_console_argument = "own_console";

BOOL WINAPI ignore_interrupt(DWORD) { return TRUE; }

// Ctrl+C reaches every program of a console, so the test must not share that of CTest.
int run_in_own_console(int argc, char** argv) {
    std::string command;
    for (int index = 0; index < argc; ++index) {
        command += '"' + std::string(argv[index]) + "\" ";
    }
    command += own_console_argument;
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                        nullptr, &startup, &process)) {
        std::puts("KILLER FAIL: cannot start itself");
        return 1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(process.hProcess, &exit_code);
    return static_cast<int>(exit_code);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        return 1;
    }
    const bool interrupts = std::strcmp(argv[1], "interrupt") == 0;
    if (interrupts) {
        if (argc == 4) {
            return run_in_own_console(argc, argv);
        }
        // A parent may have turned Ctrl+C off, which is inherited.
        SetConsoleCtrlHandler(nullptr, FALSE);
        SetConsoleCtrlHandler(&ignore_interrupt, TRUE);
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
        '"' + std::string(argv[2]) + "\" --interval-ms 100 \"" + argv[3] + "\" grow 1500";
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
    bool has_acted = false;
    std::size_t length_before = 0;
    while (ReadFile(read_end, buffer, sizeof(buffer), &received, nullptr) && received != 0) {
        output.append(buffer, received);
        if (!has_acted && output.find("scan 2 of the 10") != std::string::npos) {
            has_acted = (interrupts ? GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0)
                                    : TerminateProcess(watch.hProcess, 1)) != FALSE;
            length_before = output.size();
        }
    }
    std::printf("%s\n", output.c_str());
    const std::string rest = output.substr(length_before);
    DWORD exit_code = 0;
    WaitForSingleObject(watch.hProcess, INFINITE);
    GetExitCodeProcess(watch.hProcess, &exit_code);
    const bool ends_well = interrupts
                               ? rest.find("[mlt watch] summary: ") != std::string::npos &&
                                     exit_code == static_cast<DWORD>(STATUS_CONTROL_C_EXIT)
                               : rest.find("SCENARIO OK") != std::string::npos &&
                                     rest.find("==== mlt: 1 leak groups, ") != std::string::npos &&
                                     rest.find("\nSummary: ") != std::string::npos;
    std::puts(has_acted && ends_well ? "KILLER OK" : "KILLER FAIL: the output is not complete");
    return 0;
}
