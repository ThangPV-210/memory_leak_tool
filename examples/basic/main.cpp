#include <mlt/mlt.h>

#include <cstdio>

int main() {
    int* const values = new int[8]{};
    std::printf("mlt %s, first value %d\n", mlt_version(), values[0]);
}
