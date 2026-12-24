#pragma once

#include "Md02Protocol.h"

namespace polyhouse {

// Provisional common XY-MD02 register profile. Confirm the exact model and
// commissioned Modbus address before enabling sensor-based control.
constexpr Md02Profile kEnvironmentSensorProfile{
    2, 0x04, 0x0001, 2, 0.1f, 0.1f};
constexpr int kEnvironmentSensorBaud = 9600;
constexpr uint32_t kEnvironmentPollPeriodMs = 2000;
constexpr uint32_t kEnvironmentResponseTimeoutMs = 350;

}  // namespace polyhouse
