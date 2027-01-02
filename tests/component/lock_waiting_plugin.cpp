#include <windows.h>

#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace {

void write_line(const char* line) {
    DWORD written = 0;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line, static_cast<DWORD>(std::strlen(line)), &written,
              nullptr);
}

constexpr std::size_t watched_code_size = 32;
bool has_detached = false;

// Runs after ExitProcess has killed the other threads.
struct GlobalState {
    void* block = nullptr;
    CRITICAL_SECTION* lock = nullptr;
    HANDLE child = nullptr;
    const unsigned char* watched_code = nullptr;
    unsigned char expected_code[watched_code_size] = {};
    ~GlobalState() {
        std::free(block);
        if (watched_code != nullptr) {
            const bool is_same = std::memcmp(watched_code, expected_code, watched_code_size) == 0;
            write_line(is_same ? "code unchanged\n" : "SCENARIO FAIL: code changed\n");
        }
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
    state.lock = lock;
    state.child = child;
}

extern "C" __declspec(dllexport) void plugin_allocate() {
    state.block = std::malloc(48);
    leaked_block = std::malloc(40);
}

// The destructor checks the code once more, after mlt has tried to set its exit trap.
extern "C" __declspec(dllexport) void plugin_watch_code(const unsigned char* code) {
    std::memcpy(state.expected_code, code, watched_code_size);
    state.watched_code = code;
}

extern "C" __declspec(dllexport) void plugin_end_process(UINT exit_code) { ExitProcess(exit_code); }

extern "C" __declspec(dllexport) bool plugin_has_detached() { return has_detached; }
