#include "scenario.h"

extern "C" __declspec(dllimport) int* plugin_new_number();
extern "C" __declspec(dllimport) void plugin_delete_number(int* number);

int main() {
    delete plugin_new_number();
    plugin_delete_number(new int(4));
    mlt_report();
    return mlt::test::finish();
}
