#include <cstdint>
#include <new>

#include "scenario.h"

namespace {

int handler_calls = 0;

void give_up() {
    ++handler_calls;
    std::set_new_handler(nullptr);
}

template <class Allocate>
bool throws_bad_alloc(Allocate allocate) {
    try {
        mlt::test::keep(allocate());
    } catch (const std::bad_alloc&) {
        return true;
    }
    return false;
}

}  // namespace

int main() {
    const volatile std::size_t huge = SIZE_MAX / 2;
    constexpr std::align_val_t alignment{64};
    mlt::test::check(::operator new(huge, std::nothrow) == nullptr, "nothrow new");
    mlt::test::check(::operator new[](huge, std::nothrow) == nullptr, "nothrow new[]");
    mlt::test::check(::operator new(huge, alignment, std::nothrow) == nullptr, "aligned nothrow");
    mlt::test::check(throws_bad_alloc([&] { return ::operator new(huge); }), "new throws");
    mlt::test::check(throws_bad_alloc([&] { return ::operator new[](huge, alignment); }),
                     "aligned new[] throws");
    std::set_new_handler(&give_up);
    mlt::test::check(throws_bad_alloc([&] { return ::operator new(huge); }), "new after handler");
    mlt::test::check(handler_calls == 1, "new handler runs");
    mlt_report();
    return mlt::test::finish();
}
