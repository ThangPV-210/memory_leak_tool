#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

// Usage: ROUNDS LONGEST_MS EXPECTED PROGRAM [ARGUMENT]. Every run ends in time, with one report.
namespace {

std::string read_all(HANDLE pipe) {
    std::string text;
    char buffer[4096];
    DWORD read = 0;
    while (ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) && read != 0) {
        text.append(buffer, read);
    }
    return text;
}

int count(const std::string& text, const char* part) {
    int found = 0;
    for (std::size_t start = 0; (start = text.find(part, start)) != std::string::npos; ++start) {
        ++found;
    }
    return found;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        return 1;
    }
    const int rounds = std::atoi(argv[1]);
    const ULONGLONG longest_ms = std::strtoull(argv[2], nullptr, 10);
    const char* const expected = argv[3];
    std::string command = '"' + std::string(argv[4]) + '"';
    for (int index = 5; index < argc; ++index) {
        command += ' ' + std::string(argv[index]);
    }
    int slow_runs = 0;
    int wrong_runs = 0;
    ULONGLONG slowest_ms = 0;
    for (int round = 0; round < rounds; ++round) {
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
        PROCESS_INFORMATION process{};
        const ULONGLONG start = GetTickCount64();
        if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                            &startup, &process)) {
            std::printf("SCENARIO FAIL: cannot start %s\n", argv[4]);
            return 1;
        }
        CloseHandle(write_end);
        std::string output;
        std::thread reader([&] { output = read_all(read_end); });
        constexpr DWORD hang_ms = 15000;
        if (WaitForSingleObject(process.hProcess, hang_ms) == WAIT_TIMEOUT) {
            TerminateProcess(process.hProcess, 1);
        }
        const ULONGLONG elapsed_ms = GetTickCount64() - start;
        reader.join();
        CloseHandle(read_end);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        slowest_ms = elapsed_ms > slowest_ms ? elapsed_ms : slowest_ms;
        slow_runs += elapsed_ms > longest_ms ? 1 : 0;
        if (count(output, "\nSummary: ") != 1 || count(output, expected) != 1 ||
            output.find("SCENARIO FAIL") != std::string::npos) {
            ++wrong_runs;
            std::printf("%s\n", output.c_str());
        }
    }
    std::printf("%d runs, %d slow, %d without the right report, slowest %llu ms\n", rounds,
                slow_runs, wrong_runs, slowest_ms);
    std::puts(slow_runs == 0 && wrong_runs == 0 ? "REPEAT OK" : "SCENARIO FAIL");
    return 0;
}
