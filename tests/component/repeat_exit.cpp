#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

// Usage: ROUNDS LONGEST_MS EXPECTED PROGRAM [ARGUMENT]. Every run ends in time, with one report and
// exit code 0. Set REPEAT_EXIT_CRT_CRASHES for a program that its CRT crashes without mlt too.
// Give "busy" for EXPECTED to check the report of static_crt_busy_exit in either of its forms.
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

// The provisional report also lists the block that a DLL destructor would have freed, and those in
// use by the CRT when the snapshot was taken; nothing else may be there.
bool is_busy_report(const std::string& text) {
    const int provisional_count = count(text, "[mlt] provisional exit report, taken before DLL ");
    if (provisional_count == 0) {
        return count(text, "==== mlt: 2 leak groups, 2 blocks, 64 bytes ====") == 1;
    }
    const int unsure_count = count(text, "; may belong to the C runtime\n");
    return provisional_count == 1 &&
           count(text, "because a terminated thread holds a lock\n") == 1 &&
           count(text, ": warning MLT001: ") == unsure_count + 3 &&
           count(text, "48 bytes in 1 blocks (48 B each)\n") == 1 &&
           count(text, " plugin_keep_block <- ") == 1 &&
           count(text, "40 bytes in 1 blocks (40 B each)\n") == 1 &&
           count(text, " plugin_leak_block <- ") == 1 &&
           count(text, "24 bytes in 1 blocks (24 B each)\n") == 1;
}

bool is_expected(const std::string& text, const std::string& expected) {
    return expected == "busy" ? is_busy_report(text) : count(text, expected.c_str()) == 1;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 5) {
        return 1;
    }
    const int rounds = std::atoi(argv[1]);
    const ULONGLONG longest_ms = std::strtoull(argv[2], nullptr, 10);
    const std::string expected = argv[3];
    std::string command = '"' + std::string(argv[4]) + '"';
    for (int index = 5; index < argc; ++index) {
        command += ' ' + std::string(argv[index]);
    }
    const bool crt_crashes = GetEnvironmentVariableA("REPEAT_EXIT_CRT_CRASHES", nullptr, 0) != 0;
    if (!crt_crashes) {
        // Error reporting holds a crashed thread back, so the process could end before it shows.
        SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    }
    int slow_runs = 0;
    int bad_exits = 0;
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
        DWORD exit_code = 0;
        GetExitCodeProcess(process.hProcess, &exit_code);
        if (exit_code != 0) {
            bad_exits += crt_crashes ? 0 : 1;
            std::printf("exit code 0x%08lX\n", exit_code);
        }
        CloseHandle(read_end);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        slowest_ms = elapsed_ms > slowest_ms ? elapsed_ms : slowest_ms;
        slow_runs += elapsed_ms > longest_ms ? 1 : 0;
        if (count(output, "\nSummary: ") != 1 || !is_expected(output, expected) ||
            output.find("SCENARIO FAIL") != std::string::npos) {
            ++wrong_runs;
            std::printf("%s\n", output.c_str());
        }
    }
    std::printf("%d runs, %d slow, %d without the right report, %d bad exits, slowest %llu ms\n",
                rounds, slow_runs, wrong_runs, bad_exits, slowest_ms);
    std::puts(slow_runs == 0 && wrong_runs == 0 && bad_exits == 0 ? "REPEAT OK" : "SCENARIO FAIL");
    return 0;
}
