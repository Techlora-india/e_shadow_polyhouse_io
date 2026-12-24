#pragma once

#include <cstddef>
#include <cstdint>

namespace polyhouse {

struct EnergyMeterReadings {
  float voltage_l1_v;
  float voltage_l2_v;
  float voltage_l3_v;
  float current_l1_a;
  float current_l2_a;
  float current_l3_a;
  float total_active_power_kw;
  float total_power_factor;
  float frequency_hz;
  float total_active_energy_kwh;
};

bool decode_energy_meter_registers(
    const std::uint16_t* voltage_current_registers,
    std::size_t voltage_current_count, const std::uint16_t* power_registers,
    std::size_t power_count, const std::uint16_t* total_kwh_registers,
    std::size_t total_kwh_count, EnergyMeterReadings& readings);

}  // namespace polyhouse
