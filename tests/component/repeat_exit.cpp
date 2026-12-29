#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "busy_report.h"

// Usage: ROUNDS LONGEST_MS EXPECTED PROGRAM [ARGUMENT]. Every run ends in time, with one report and
// exit code 0. Set REPEAT_EXIT_CRT_CRASHES for a program that its CRT crashes or hangs without mlt
// too; it must still print its report.
// Set REPEAT_EXIT_REJECTED to a text that no run may print.
// Give "busy" for EXPECTED to check the report of static_crt_busy_exit; see busy_report.h.
// With "busy_rate" few runs may list blocks of the killed thread.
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

}  // namespace

using mlt::test::count;

int main(int argc, char** argv) {
    if (argc < 5) {
        return 1;
    }
    const int rounds = std::atoi(argv[1]);
    const ULONGLONG longest_ms = std::strtoull(argv[2], nullptr, 10);
    const std::string expected = argv[3];
    const bool checks_rate = expected == "busy_rate";
    const mlt::test::BusyReportCheck busy_report(argv[4], argc > 5 ? argv[5] : "");
    std::string command = '"' + std::string(argv[4]) + '"';
    for (int index = 5; index < argc; ++index) {
        command += ' ' + std::string(argv[index]);
    }
    const bool crt_crashes = GetEnvironmentVariableA("REPEAT_EXIT_CRT_CRASHES", nullptr, 0) != 0;
    // Error reporting delays a crash, which can hide it or save the report; CMake turns it off.
    SetErrorMode(crt_crashes ? 0 : SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    char rejected[256] = "";
    GetEnvironmentVariableA("REPEAT_EXIT_REJECTED", rejected, sizeof(rejected));
    int slow_runs = 0;
    int bad_exits = 0;
    int wrong_runs = 0;
    int held_runs = 0;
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
        const bool hangs = WaitForSingleObject(process.hProcess, hang_ms) == WAIT_TIMEOUT;
        if (hangs) {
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
        slow_runs += elapsed_ms > longest_ms && !(hangs && crt_crashes) ? 1 : 0;
        bool is_expected = count(output, expected) == 1;
        if (expected == "busy" || checks_rate) {
            const mlt::test::BusyReport report = busy_report.check(output);
            is_expected = report != mlt::test::BusyReport::wrong;
            held_runs += report == mlt::test::BusyReport::with_held_blocks ? 1 : 0;
        }
        if (count(output, "\nSummary: ") != 1 || !is_expected ||
            output.find("SCENARIO FAIL") != std::string::npos ||
            (rejected[0] != '\0' && output.find(rejected) != std::string::npos)) {
            ++wrong_runs;
            std::printf("%s\n", output.c_str());
        }
    }
    std::printf("%d runs, %d slow, %d without the right report, %d bad exits, slowest %llu ms\n",
                rounds, slow_runs, wrong_runs, bad_exits, slowest_ms);
    // The kill rarely hits a held block: in 2% of the runs, against 30% when mlt misses late calls.
    constexpr int most_held_percent = 15;
    const bool is_held_too_often = checks_rate && held_runs * 100 > rounds * most_held_percent;
    std::printf("%d runs list blocks of the killed thread\n", held_runs);
    std::puts(slow_runs == 0 && wrong_runs == 0 && bad_exits == 0 && !is_held_too_often
                  ? "REPEAT OK"
                  : "SCENARIO FAIL");
    return 0;
}
