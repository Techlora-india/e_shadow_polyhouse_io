#pragma once

#include <cstddef>
#include <cstdint>

#include "LocalApp.h"

namespace polyhouse {

std::size_t make_dwin_telemetry(const LocalState& state, bool sensor_fresh,
                                std::uint8_t* frames,
                                std::size_t capacity);

}  // namespace polyhouse
