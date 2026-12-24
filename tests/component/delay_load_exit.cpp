#include <windows.h>

#include <cstdlib>

#include "lock_holder.h"
#include "scenario.h"

namespace {

constexpr DWORD resume_delay_ms = 500;

HMODULE plugin = nullptr;
HANDLE unload_started = nullptr;
bool resumes_holder = true;

void call_plugin(const char* name) { reinterpret_cast<void (*)()>(GetProcAddress(plugin, name))(); }

DWORD WINAPI resume_worker(void*) {
    WaitForSingleObject(unload_started, INFINITE);
    Sleep(resume_delay_ms);
    ResumeThread(mlt::test::worker);
    return 0;
}

// Built before the mlt lifetime object, so destroyed past the exit point with the threads alive.
struct LateUnload {
    ~LateUnload() {
        if (plugin == nullptr) {
            return;
        }
        const bool caught = mlt::test::suspend_lock_holder();
        mlt::test::check(caught, "worker caught holding the mlt lock");
        // A worker that was not caught still runs, and a late resume would undo its parking.
        if (caught) {
            SetEvent(unload_started);
        }
        FreeLibrary(plugin);
        if (!resumes_holder) {
            mlt::test::finish();
            return;
        }
        mlt::test::park_lock_workers();
    }
};

#pragma warning(disable : 4074)
#pragma init_seg(compiler)
LateUnload late_unload;

}  // namespace

// With an argument the thread keeps the lock for good.
int main(int argument_count, char**) {
    resumes_holder = argument_count == 1;
    plugin = LoadLibraryW(L"global_plugin.dll");
    // Loads mlt.dll only now, so the exit report waits for a DLL that FreeLibrary can unload.
    mlt_version();
    call_plugin("plugin_keep_block");
    call_plugin("plugin_leak_block");
    mlt::test::keep(std::malloc(24));
    unload_started = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (resumes_holder) {
        CreateThread(nullptr, 0, &resume_worker, nullptr, 0, nullptr);
    }
    mlt::test::start_lock_workers();
    return resumes_holder ? mlt::test::finish() : 0;
}
