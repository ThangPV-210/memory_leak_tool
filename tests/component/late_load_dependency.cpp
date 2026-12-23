#include <cstdlib>

namespace {

void* volatile kept_block = nullptr;

struct GlobalLeak {
    GlobalLeak() { kept_block = std::malloc(105); }
};
GlobalLeak global_leak;

}  // namespace

extern "C" __declspec(dllexport) void dependency_leak() { kept_block = std::malloc(106); }
