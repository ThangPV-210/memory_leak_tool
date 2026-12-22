#pragma once

namespace mlt::runtime {

// True when the loaded image looks like a /MT or /MTd build: it imports what the startup of a
// static CRT needs, but not the startup of a shared CRT. Goes by import names only.
bool links_static_crt(const unsigned char* base);

}  // namespace mlt::runtime
