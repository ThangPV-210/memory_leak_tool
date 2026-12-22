#include <cstdint>
#include <new>

#include "scenario.h"

namespace {

struct alignas(64) CacheLine {
    unsigned char bytes[64];
};

bool is_aligned(const void* block, std::size_t alignment) {
    return reinterpret_cast<std::uintptr_t>(block) % alignment == 0;
}

// Every replaced variant, each freed by its counterpart.
void run_all_variants() {
    constexpr std::align_val_t alignment{128};
    ::operator delete(::operator new(10));
    ::operator delete(::operator new(10), std::size_t{10});
    ::operator delete(::operator new(10, std::nothrow), std::nothrow);
    ::operator delete[](::operator new[](10));
    ::operator delete[](::operator new[](10), std::size_t{10});
    ::operator delete[](::operator new[](10, std::nothrow), std::nothrow);
    void* const single = ::operator new(10, alignment);
    void* const array = ::operator new[](10, alignment, std::nothrow);
    mlt::test::check(is_aligned(single, 128) && is_aligned(array, 128), "128-byte alignment");
    ::operator delete(single, alignment);
    ::operator delete[](array, alignment, std::nothrow);
    ::operator delete(::operator new(10, alignment, std::nothrow), std::size_t{10}, alignment);
    ::operator delete[](::operator new[](10, alignment), std::size_t{10}, alignment);
    ::operator delete(::operator new(10, alignment), alignment, std::nothrow);
    ::operator delete[](::operator new[](10, alignment), alignment);
    ::operator delete(nullptr);
    ::operator delete[](nullptr, alignment);
}

}  // namespace

int main() {
    run_all_variants();
    delete new CacheLine;
    delete[] new CacheLine[3];
    CacheLine* const leaked = new CacheLine[2];
    mlt::test::check(is_aligned(leaked, 64), "64-byte alignment");
    mlt::test::keep(leaked);
    mlt_report();
    return mlt::test::finish();
}
