#pragma once

#include <cstddef>

#include "core/option_parser.h"

namespace mlt::runtime {

// Written once in DllMain, read-only afterwards.
struct RuntimeState {
    core::Options options;
    std::size_t hooked_module_count = 0;
    bool is_active = false;
};

const RuntimeState& runtime_state();

}  // namespace mlt::runtime
