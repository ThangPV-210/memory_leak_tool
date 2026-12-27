#include <cstdlib>
#include <cstring>
#include <locale>

#include "scenario.h"
#include "unhooked_crt.h"

namespace {

// Large, so the heap hands the freed address straight to the next block of this size.
constexpr std::size_t mask_count = 100'000;
constexpr int max_round_count = 1000;

char text[mask_count * sizeof(std::ctype_base::mask)] = {};

std::ctype_base::mask* free_table_in_msvcp() {
    auto* const table = new std::ctype_base::mask[mask_count]();
    // The locale deletes the facet, and the facet deletes its table inside msvcp140.dll.
    const std::locale owner(std::locale::classic(), new std::ctype<char>(table, true));
    return table;
}

}  // namespace

int main() {
    std::memset(text, 'a', sizeof(text) - 1);
    bool reused = false;
    for (int round = 0; round < max_round_count && !reused; ++round) {
        const void* const table = free_table_in_msvcp();
        // mlt does not see this _strdup, so only a stale record could tell it about the block.
        char* const copy = mlt::test::unseen_strdup(text);
        reused = copy == table;
        std::free(copy);
    }
    mlt::test::check(reused, "_strdup reuses the address of the table");
    free_table_in_msvcp();

    mlt::test::keep(new char[24]);
    std::free(mlt::test::kept_block);
    mlt_report();
    return mlt::test::finish();
}
