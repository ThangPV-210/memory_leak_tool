#pragma once

#include "core/module_list.h"

namespace mlt::runtime {

// Reads the headers of a mapped PE64 image; size is 0 when the image is not one.
core::ModuleIdentity read_module_identity(const unsigned char* base);

}  // namespace mlt::runtime
