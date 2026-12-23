#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

// Runs a program with its arguments as its debugger, prints what it sends there and drops its
// stderr.
namespace {

void print_debug_string(HANDLE process, const OUTPUT_DEBUG_STRING_INFO& info) {
    std::vector<char> text(info.nDebugStringLength);
    if (info.fUnicode == 0 && !text.empty() &&
        ReadProcessMemory(process, info.lpDebugStringData, text.data(), text.size(), nullptr)) {
        // The length counts the terminating NUL.
        std::fwrite(text.data(), 1, text.size() - 1, stdout);
    }
}

DWORD run_until_exit(HANDLE process) {
    // The loader raises one breakpoint of its own at startup.
    bool passed_loader_breakpoint = false;
    DEBUG_EVENT event{};
    while (WaitForDebugEvent(&event, INFINITE)) {
        DWORD verdict = DBG_CONTINUE;
        if (event.dwDebugEventCode == OUTPUT_DEBUG_STRING_EVENT) {
            print_debug_string(process, event.u.DebugString);
        } else if (event.dwDebugEventCode == CREATE_PROCESS_DEBUG_EVENT) {
            CloseHandle(event.u.CreateProcessInfo.hFile);
        } else if (event.dwDebugEventCode == LOAD_DLL_DEBUG_EVENT) {
            CloseHandle(event.u.LoadDll.hFile);
        } else if (event.dwDebugEventCode == EXCEPTION_DEBUG_EVENT) {
            const DWORD code = event.u.Exception.ExceptionRecord.ExceptionCode;
            if (code != EXCEPTION_BREAKPOINT || passed_loader_breakpoint) {
                verdict = DBG_EXCEPTION_NOT_HANDLED;
            }
            passed_loader_breakpoint = true;
        }
        ContinueDebugEvent(event.dwProcessId, event.dwThreadId, verdict);
        if (event.dwDebugEventCode == EXIT_PROCESS_DEBUG_EVENT) {
            return event.u.ExitProcess.dwExitCode;
        }
    }
    return GetLastError();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        return 1;
    }
    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    const HANDLE null_device =
        CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable,
                    OPEN_EXISTING, 0, nullptr);
    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = null_device;
    startup.hStdError = null_device;
    std::string command = '"' + std::string(argv[1]) + '"';
    for (int index = 2; index < argc; ++index) {
        command += ' ' + std::string(argv[index]);
    }
    PROCESS_INFORMATION process{};
    if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, DEBUG_ONLY_THIS_PROCESS,
                        nullptr, nullptr, &startup, &process)) {
        std::printf("SCENARIO FAIL: cannot start %s\n", argv[1]);
        return 1;
    }
    const DWORD exit_code = run_until_exit(process.hProcess);
    std::printf("program exited with %lu\n", exit_code);
    return 0;
}
