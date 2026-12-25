#include "thread_block.h"

namespace {

thread_local mlt::test::ThreadBlock plugin_block;

}  // namespace

extern "C" __declspec(dllexport) bool plugin_has_block() { return plugin_block.block != nullptr; }
