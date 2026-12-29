#pragma once

#include "runtime/stub_patch.h"

namespace mlt::runtime {

// Gets everything ready at the start, so the exit only has to write a few bytes. Changes no code.
void prepare_exit_trap();
// Makes ntdll call the handler right before an exiting process ends itself, with the status it ends
// with. Any lock may be held then, so the handler may take none.
PatchState set_exit_trap(void (*handler)(LONG status));

}  // namespace mlt::runtime
