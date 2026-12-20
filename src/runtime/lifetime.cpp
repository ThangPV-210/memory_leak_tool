#include <windows.h>

// The lib segment runs before user globals, so this object is destroyed after all of them.
#pragma warning(disable : 4073)
#pragma init_seg(lib)

extern "C" __declspec(dllimport) void mlt_report_at_exit(void);
extern "C" IMAGE_DOS_HEADER __ImageBase;

// mlt.h forces this symbol in, which pulls the lifetime object out of the static library.
extern "C" const int mlt_lifetime_anchor = 0;

namespace mlt::runtime {

namespace {

class Lifetime {
public:
    Lifetime() noexcept {}
    ~Lifetime() {
        // Only the exe reports here; a DLL's globals die under the loader lock.
        if (GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(&__ImageBase)) {
            mlt_report_at_exit();
        }
    }
    Lifetime(const Lifetime&) = delete;
    Lifetime& operator=(const Lifetime&) = delete;
};

Lifetime lifetime;

}  // namespace

}  // namespace mlt::runtime
