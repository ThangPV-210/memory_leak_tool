#pragma once

#include <cstdint>

namespace mlt::core {

// MurmurHash3 finalizer; spreads 16-byte aligned addresses over all bits.
inline std::uint64_t mix64(std::uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
}

}  // namespace mlt::core
