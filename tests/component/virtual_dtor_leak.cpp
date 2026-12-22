#include "scenario.h"

namespace {

struct Shape {
    int id = 0;
};

struct Polygon : Shape {
    int* points = new int[12];
    ~Polygon() { delete[] points; }
};

}  // namespace

int main() {
    // Shape has no virtual destructor, so ~Polygon never runs.
    Shape* const shape = new Polygon;
    delete shape;
    mlt_report();
    return mlt::test::finish();
}
