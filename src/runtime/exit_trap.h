#pragma once

#include "runtime/stub_patch.h"

namespace mlt::runtime {

// Gets everything ready at the start, so the exit only has to write a few bytes. Changes no code.
void prepare_exit_trap();
// Windows ends an exiting process at once when it waits for a lock that a killed thread held.
// Makes ntdll call the handler right before that; any lock may be held then, so it may take none.
PatchState set_exit_trap(void (*handler)());

}  // namespace mlt::runtime
