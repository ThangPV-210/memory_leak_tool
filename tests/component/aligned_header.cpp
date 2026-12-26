#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "scenario.h"
#include "unhooked_crt.h"

namespace {

struct alignas(32) WideHandle {
    unsigned char bytes[32] = {};
    ~WideHandle() { bytes[0] = 1; }
};

#ifdef _DEBUG
constexpr int base_index = -2;
#else
constexpr int base_index = -1;
#endif
constexpr unsigned char gap_byte = 0xed;

template <class T>
T* hidden(T* block) {
    mlt::test::keep(block);
    return static_cast<T*>(mlt::test::kept_block);
}

void* read_base(void* aligned_block) { return static_cast<void**>(aligned_block)[base_index]; }

// Writes what _aligned_malloc keeps below an aligned block that starts at base.
void write_header(void* aligned_block, void* base, unsigned char gap) {
    void** const header = static_cast<void**>(aligned_block);
    std::memset(header - 1, gap, sizeof(void*));
    header[base_index] = base;
}

}  // namespace

int main() {
    // The header names a live block that does not contain the address. mlt has no record of either.
    char* const foreign = static_cast<char*>(mlt::test::unseen_recalloc(nullptr, 1, 64));
    char* const other = static_cast<char*>(mlt::test::unseen_recalloc(nullptr, 1, 256));
    write_header(other + 64, foreign, gap_byte);
    _aligned_free(hidden(other + 64));
#ifdef _DEBUG
    // The debug CRT always fills the gap.
    write_header(other + 64, other, 0);
#endif
    _aligned_free(hidden(other + 64));
    std::free(foreign);
    std::free(other);

    // The unused bytes of the cookie still hold the header of the block's previous owner.
    WideHandle* const handles = new WideHandle[2];
    void* const block = reinterpret_cast<unsigned char*>(handles) - sizeof(WideHandle);
    write_header(handles, read_base(block), gap_byte);
    mlt::test::check(_aligned_realloc(hidden(handles), 500, 64) == nullptr, "an array element");
    delete hidden(handles);

    mlt_report();
    mlt::test::check_crt_leaks(0, 0);
    return mlt::test::finish();
}
