#include <windows.h>

#include <cstdlib>
#include <cstring>

namespace {

void write_line(const char* line) {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line, static_cast<DWORD>(std::strlen(line)), &written,
              nullptr);
}

bool has_detached = false;

// Runs after ExitProcess has killed the other threads.
struct GlobalState {
    void* block = nullptr;
    CRITICAL_SECTION* lock = nullptr;
    HANDLE child = nullptr;
    ~GlobalState() {
        std::free(block);
        if (child != nullptr) {
            end_child();
        }
        if (lock != nullptr) {
            EnterCriticalSection(lock);
        }
        write_line("plugin detached\n");
        has_detached = true;
    }
    void end_child() const {
        // The status Windows uses for an orphaned lock, but for another process.
        constexpr DWORD status = 0xC000004B;
        TerminateProcess(child, status);
        WaitForSingleObject(child, INFINITE);
        DWORD exit_code = 0;
        GetExitCodeProcess(child, &exit_code);
        write_line(exit_code == status ? "child ended\n" : "SCENARIO FAIL: child exit code\n");
    }
};

GlobalState state;
void* volatile leaked_block = nullptr;

}  // namespace

extern "C" __declspec(dllexport) void plugin_prepare(CRITICAL_SECTION* lock, HANDLE child) {
    state.block = std::malloc(48);
    leaked_block = std::malloc(40);
    state.lock = lock;
    state.child = child;
}

extern "C" __declspec(dllexport) void plugin_end_process(UINT exit_code) { ExitProcess(exit_code); }

extern "C" __declspec(dllexport) bool plugin_has_detached() { return has_detached; }
