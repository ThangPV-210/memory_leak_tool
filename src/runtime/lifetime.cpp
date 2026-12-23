#include <windows.h>

// The lib segment runs before user globals, so this object is destroyed after all of them.
#pragma warning(disable : 4073)
#pragma init_seg(lib)

extern "C" __declspec(dllimport) void mlt_report_at_exit(void);
extern "C" __declspec(dllimport) void mlt_prepare_at_start(void);
extern "C" IMAGE_DOS_HEADER __ImageBase;

// mlt.h forces this symbol in, which pulls the lifetime object out of the static library.
extern "C" const int mlt_lifetime_anchor = 0;

namespace mlt::runtime {

namespace {

// Only the exe's object acts; a DLL's globals live and die under the loader lock.
bool is_in_exe() { return GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(&__ImageBase); }

class Lifetime {
public:
    Lifetime() noexcept {
        // A delay-loaded mlt.dll must not load before its first use.
        if (is_in_exe() && GetModuleHandleW(L"mlt.dll") != nullptr) {
            mlt_prepare_at_start();
        }
    }
    ~Lifetime() {
        if (is_in_exe()) {
            mlt_report_at_exit();
        }
    }
    Lifetime(const Lifetime&) = delete;
    Lifetime& operator=(const Lifetime&) = delete;
};

Lifetime lifetime;

}  // namespace

}  // namespace mlt::runtime
