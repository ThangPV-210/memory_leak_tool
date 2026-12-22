#pragma once

namespace mlt::runtime {

// True when the import names show the startup of a static CRT (/MT, /MTd) and not of a shared one.
bool links_static_crt(const unsigned char* base);

}  // namespace mlt::runtime
