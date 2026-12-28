#include <windows.h>

#include "core/formatter.h"
#include "core/option_parser.h"
#include "runtime/capture.h"
#include "runtime/exit_trap.h"
#include "runtime/heap_ids.h"
#include "runtime/hooks_iat.h"
#include "runtime/modules.h"
#include "runtime/record_drop.h"
#include "runtime/registry.h"
#include "runtime/release_check.h"
#include "runtime/report.h"
#include "runtime/runtime.h"
#include "runtime/watch_collector.h"

namespace mlt::runtime {

namespace {

constexpr DWORD max_options_length = 1024;

RuntimeState state;

// Quotes values so stray spaces such as 'quiet=1 ' are visible.
void print_option_error(const core::OptionError& error, void*) {
    char line[max_options_length + 64];
    core::Formatter out(line, sizeof(line));
    out.put("[mlt] MLT_OPTIONS: ");
    if (error.status == core::OptionStatus::missing_equals) {
        out.put("missing '=' in '");
        out.put(error.key);
        out.put('\'');
    } else if (error.status == core::OptionStatus::unknown_key) {
        out.put("unknown option '");
        out.put(error.key);
        out.put('\'');
    } else {
        out.put("invalid value '");
        out.put(error.value);
        out.put("' for '");
        out.put(error.key);
        out.put('\'');
    }
    out.put('\n');
    write_stderr({line, out.length()});
}

void load_options() {
    char text[max_options_length];
    const DWORD length = GetEnvironmentVariableA("MLT_OPTIONS", text, max_options_length);
    if (length == 0) {
        return;
    }
    if (length >= max_options_length) {
        write_stderr("[mlt] MLT_OPTIONS is too long, ignored\n");
        return;
    }
    core::parse_options({text, length}, state.options, &print_option_error);
}

// Runs under the loader lock: no CRT allocation, no LoadLibrary, no threads.
void initialize(HMODULE self_module) {
    load_options();
    if (!state.options.enabled) {
        return;
    }
    LoadedModules loaded;
    if (!init_registry() || !init_capture(self_module, state.options.stack_depth) ||
        !init_modules(loaded)) {
        write_stderr("[mlt] init failed, leak tracking is off\n");
        return;
    }
    init_release_check(self_module);
    init_heap_ids();
    init_late_drops();
    prepare_exit_trap();
    state.hooked_module_count =
        install_iat_hooks(self_module, loaded, state.options.hook_system_modules);
    state.is_active = true;
}

}  // namespace

const RuntimeState& runtime_state() { return state; }

}  // namespace mlt::runtime

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        if (!mlt::runtime::is_watch_requested()) {
            DisableThreadLibraryCalls(instance);
        }
        // Pinned: unhooking could touch unloaded modules' IATs or race threads inside hooks.
        // ntdll jumps into mlt.dll once the exit trap is set, so without the pin nothing is
        // patched.
        HMODULE pinned = nullptr;
        if (GetModuleHandleExW(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                reinterpret_cast<LPCWSTR>(&DllMain), &pinned)) {
            mlt::runtime::initialize(instance);
            if (mlt::runtime::runtime_state().is_active) {
                mlt::runtime::warn_if_unwatchable(reserved == nullptr);
            }
        }
    } else if (reason == DLL_THREAD_DETACH) {
        mlt::runtime::note_thread_end();
    } else if (reason == DLL_PROCESS_DETACH && reserved != nullptr) {
        // Pinned, so detach means process exit; prints when the exit report never ran.
        mlt::runtime::write_fallback_report();
    }
    return TRUE;
}
