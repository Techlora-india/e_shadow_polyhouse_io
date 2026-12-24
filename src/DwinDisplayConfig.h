#pragma once

#include <cstddef>
#include <cstdint>

namespace polyhouse {

struct DwinDisplayMap {
  std::uint16_t humidity_vp;
  std::uint16_t temperature_vp;
  std::uint16_t status_vp;
  std::size_t status_text_capacity;
};

// Addresses and whole-number values follow the supplied DWIN mapping note.
constexpr DwinDisplayMap kDwinDisplayMap{0x2000, 0x2002, 0x3000, 16};

}  // namespace polyhouse
