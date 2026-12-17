#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include <mlt/mlt.h>

namespace {

// Each scenario leaks on purpose; the tester checks the exit report by hand.
struct Scenario {
    const char* name;
    const char* what_to_check;
    void (*run)();
};

int failed_check_count = 0;
void* volatile kept_block = nullptr;

// Records a failure and keeps going, so one run lists every broken check.
void check(bool passed, const char* what) {
    if (!passed) {
        std::fprintf(stderr, "MANUAL CHECK FAILED: %s\n", what);
        ++failed_check_count;
    }
}

__declspec(noinline) std::vector<std::string>* load_names() {
    return new std::vector<std::string>{"alpha", "beta with a name too long for SSO"};
}

__declspec(noinline) void run_click_report() {
    kept_block = load_names();
    kept_block = std::malloc(128);
}

__declspec(noinline) void run_single_leak() { kept_block = std::malloc(64); }

const Scenario scenarios[] = {
    {"click_report",
     "VS Code: run the task 'mlt: click_report' in examples/vscode; every MLT001 line shows in "
     "Problems and a click opens manual_scenarios.cpp at the leaking line",
     &run_click_report},
    {"color_terminal",
     "Windows Terminal: header bold and 'warning MLT001' yellow; with NO_COLOR=1 or 2>file "
     "there are no escape codes",
     &run_single_leak},
    {"debugger_output",
     "Visual Studio F5 (or DebugView): the same report shows in the Output window, without color",
     &run_single_leak},
};

const Scenario* find_scenario(const char* name) {
    for (const Scenario& scenario : scenarios) {
        if (std::strcmp(scenario.name, name) == 0) {
            return &scenario;
        }
    }
    return nullptr;
}

const Scenario* choose_from_menu() {
    std::printf("mlt manual scenarios:\n");
    for (std::size_t index = 0; index < std::size(scenarios); ++index) {
        std::printf("  %zu. %s\n     %s\n", index + 1, scenarios[index].name,
                    scenarios[index].what_to_check);
    }
    std::printf("Pick a number: ");
    std::size_t choice = 0;
    if (scanf_s("%zu", &choice) != 1 || choice == 0 || choice > std::size(scenarios)) {
        return nullptr;
    }
    return &scenarios[choice - 1];
}

}  // namespace

int main(int argc, char** argv) {
    const Scenario* scenario = argc > 1 ? find_scenario(argv[1]) : choose_from_menu();
    if (scenario == nullptr) {
        std::fprintf(stderr, "unknown scenario\n");
        return 2;
    }
    std::fprintf(stderr, "running %s; check: %s\n", scenario->name, scenario->what_to_check);
    check(GetModuleHandleW(L"mlt.dll") != nullptr, "mlt.dll is loaded");
    scenario->run();
    if (failed_check_count != 0) {
        std::fprintf(stderr, "%d manual checks failed\n", failed_check_count);
    }
    // The leak report prints after this, when the process exits.
    return failed_check_count == 0 ? 0 : 1;
}
