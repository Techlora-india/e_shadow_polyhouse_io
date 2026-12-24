#pragma once

#include <cstdint>

namespace polyhouse {

// Debug-only candidate copied from the older project prototype. The meter
// register map, slave address and word order are not manufacturer-verified.
constexpr std::uint8_t kEnergyMeterAddress = 5;
constexpr std::uint8_t kEnergyMeterFunction = 0x04;
constexpr std::uint16_t kEnergyMeterVoltageCurrentRegister = 0x0000;
constexpr std::uint16_t kEnergyMeterVoltageCurrentCount = 12;
constexpr std::uint16_t kEnergyMeterPowerRegister = 0x0034;
constexpr std::uint16_t kEnergyMeterPowerCount = 20;
constexpr std::uint16_t kEnergyMeterTotalKwhRegister = 0x0156;
constexpr std::uint16_t kEnergyMeterTotalKwhCount = 2;
constexpr std::uint32_t kEnergyMeterPollPeriodMs = 10000;
constexpr bool kEnergyMeterProfileVerified = false;

}  // namespace polyhouse
