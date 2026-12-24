#include "EnergyMeterProtocol.h"

#include <cmath>
#include <cstring>

namespace polyhouse {
namespace {

float decode_big_endian_float(const std::uint16_t* registers) {
  const std::uint32_t bits =
      (static_cast<std::uint32_t>(registers[0]) << 16U) | registers[1];
  float value = 0.0f;
  std::memcpy(&value, &bits, sizeof(value));
  return value;
}

bool valid_voltage(float value) {
  return std::isfinite(value) && value >= 0.0f && value <= 1000.0f;
}

bool valid_current(float value) {
  return std::isfinite(value) && value >= 0.0f && value <= 100000.0f;
}

}  // namespace

bool decode_energy_meter_registers(
    const std::uint16_t* voltage_current_registers,
    std::size_t voltage_current_count, const std::uint16_t* power_registers,
    std::size_t power_count, const std::uint16_t* total_kwh_registers,
    std::size_t total_kwh_count, EnergyMeterReadings& readings) {
  if (!voltage_current_registers || voltage_current_count != 12 ||
      !power_registers || power_count != 20 || !total_kwh_registers ||
      total_kwh_count != 2) {
    return false;
  }

  EnergyMeterReadings decoded{
      decode_big_endian_float(voltage_current_registers),
      decode_big_endian_float(voltage_current_registers + 2),
      decode_big_endian_float(voltage_current_registers + 4),
      decode_big_endian_float(voltage_current_registers + 6),
      decode_big_endian_float(voltage_current_registers + 8),
      decode_big_endian_float(voltage_current_registers + 10),
      decode_big_endian_float(power_registers) / 1000.0f,
      decode_big_endian_float(power_registers + 10),
      decode_big_endian_float(power_registers + 18),
      decode_big_endian_float(total_kwh_registers)};

  if (!valid_voltage(decoded.voltage_l1_v) ||
      !valid_voltage(decoded.voltage_l2_v) ||
      !valid_voltage(decoded.voltage_l3_v) ||
      !valid_current(decoded.current_l1_a) ||
      !valid_current(decoded.current_l2_a) ||
      !valid_current(decoded.current_l3_a) ||
      !std::isfinite(decoded.total_active_power_kw) ||
      !std::isfinite(decoded.total_power_factor) ||
      decoded.total_power_factor < -1.05f ||
      decoded.total_power_factor > 1.05f ||
      !std::isfinite(decoded.frequency_hz) || decoded.frequency_hz < 0.0f ||
      decoded.frequency_hz > 100.0f ||
      !std::isfinite(decoded.total_active_energy_kwh) ||
      decoded.total_active_energy_kwh < 0.0f) {
    return false;
  }

  readings = decoded;
  return true;
}

}  // namespace polyhouse
