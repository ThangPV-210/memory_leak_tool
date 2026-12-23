#pragma once

#include "core/option_parser.h"

namespace mlt::runtime {

// Written once in DllMain, read-only afterwards.
struct RuntimeState {
    core::Options options;
    bool is_active = false;
};

const RuntimeState& runtime_state();

}  // namespace mlt::runtime
