#include "scenario.h"

namespace {

struct Registry {
    Registry() { mlt::test::keep(new char[72]); }
};

Registry registry;

}  // namespace

int main() { return mlt::test::finish(); }
