#include <stdexcept>
#include "scenario.h"

static void load_values() {
    int* const values = new int[10];
    mlt::test::keep(values);
    if (values != nullptr) {
        throw std::runtime_error("load failed");
    }
    delete[] values;
}

int main() {
    try {
        load_values();
    } catch (const std::runtime_error&) {
    }
    mlt_report();
    return mlt::test::finish();
}
