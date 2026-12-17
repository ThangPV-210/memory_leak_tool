#include <vector>
#include "scenario.h"

// The buffer is allocated inside STL code, which the report must skip.
__declspec(noinline) std::vector<int>* make_values() { return new std::vector<int>(10, 7); }

int main() {
    mlt::test::keep(make_values());
    mlt_report();
    return mlt::test::finish();
}
