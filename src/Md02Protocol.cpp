#include "Md02Protocol.h"

#include <cmath>

namespace polyhouse {
namespace {

constexpr std::uint8_t kReadRequestLength = 8;
constexpr std::uint16_t kMaximumReadRegisters = 125;
constexpr float kMinimumTemperatureC = -40.0f;
constexpr float kMaximumTemperatureC = 85.0f;
constexpr float kMinimumHumidityRhPct = 0.0f;
constexpr float kMaximumHumidityRhPct = 100.0f;

bool valid_profile(const Md02Profile& profile) {
  return profile.address != 0 && profile.address <= 247 &&
         profile.function == 0x04 && profile.register_count == 2 &&
         static_cast<std::uint32_t>(profile.first_register) +
                 profile.register_count <=
             0x10000U &&
         std::isfinite(profile.temperature_scale) &&
         profile.temperature_scale > 0.0f &&
         std::isfinite(profile.humidity_scale) &&
         profile.humidity_scale > 0.0f;
}

bool decode_temperature_humidity(const std::uint16_t* registers,
                                const Md02Profile& profile,
                                float& temperature_c,
                                float& humidity_rh_pct) {
  if (!registers) return false;
  const std::uint16_t raw_temperature = registers[0];
  const std::uint16_t raw_humidity = registers[1];
  const std::int32_t signed_temperature =
      raw_temperature <= 0x7FFF
          ? raw_temperature
          : static_cast<std::int32_t>(raw_temperature) - 0x10000;
  const float decoded_temperature =
      signed_temperature * profile.temperature_scale;
  const float decoded_humidity = raw_humidity * profile.humidity_scale;
  if (!std::isfinite(decoded_temperature) || !std::isfinite(decoded_humidity) ||
      decoded_temperature < kMinimumTemperatureC ||
      decoded_temperature > kMaximumTemperatureC ||
      decoded_humidity < kMinimumHumidityRhPct ||
      decoded_humidity > kMaximumHumidityRhPct) {
    return false;
  }
  temperature_c = decoded_temperature;
  humidity_rh_pct = decoded_humidity;
  return true;
}

}  // namespace

std::uint16_t modbus_crc16(const std::uint8_t* data, std::size_t length) {
  if (!data && length > 0) return 0;
  std::uint16_t crc = 0xFFFF;
  for (std::size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (std::uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 1U) != 0
                ? static_cast<std::uint16_t>((crc >> 1U) ^ 0xA001U)
                : static_cast<std::uint16_t>(crc >> 1U);
    }
  }
  return crc;
}

bool make_modbus_read_request(std::uint8_t address, std::uint8_t function,
                              std::uint16_t first_register,
                              std::uint16_t register_count,
                              std::uint8_t* frame,
                              std::size_t frame_capacity) {
  if (!frame || frame_capacity < kReadRequestLength || address == 0 ||
      address > 247 || (function != 0x03 && function != 0x04) ||
      register_count == 0 || register_count > kMaximumReadRegisters ||
      static_cast<std::uint32_t>(first_register) + register_count > 0x10000U) {
    return false;
  }

  frame[0] = address;
  frame[1] = function;
  frame[2] = static_cast<std::uint8_t>(first_register >> 8U);
  frame[3] = static_cast<std::uint8_t>(first_register & 0xFFU);
  frame[4] = static_cast<std::uint8_t>(register_count >> 8U);
  frame[5] = static_cast<std::uint8_t>(register_count & 0xFFU);
  const std::uint16_t crc = modbus_crc16(frame, 6);
  frame[6] = static_cast<std::uint8_t>(crc & 0xFFU);
  frame[7] = static_cast<std::uint8_t>(crc >> 8U);
  return true;
}

bool decode_modbus_read_response(std::uint8_t address, std::uint8_t function,
                                 std::uint16_t register_count,
                                 const std::uint8_t* frame,
                                 std::size_t frame_length,
                                 std::uint16_t* registers,
                                 std::size_t register_capacity) {
  if (!frame || !registers || address == 0 || address > 247 ||
      (function != 0x03 && function != 0x04) ||
      register_count == 0 || register_count > kMaximumReadRegisters ||
      register_capacity < register_count ||
      frame_length != 5U + static_cast<std::size_t>(register_count) * 2U ||
      frame[0] != address || frame[1] != function ||
      frame[2] != register_count * 2U) {
    return false;
  }

  const std::uint16_t received_crc =
      static_cast<std::uint16_t>(frame[frame_length - 2]) |
      (static_cast<std::uint16_t>(frame[frame_length - 1]) << 8U);
  if (received_crc != modbus_crc16(frame, frame_length - 2)) return false;

  for (std::size_t i = 0; i < register_count; ++i) {
    registers[i] = static_cast<std::uint16_t>(
        (static_cast<std::uint16_t>(frame[3 + i * 2]) << 8U) |
        frame[4 + i * 2]);
  }
  return true;
}

bool make_md02_read_request(const Md02Profile& profile, std::uint8_t* frame,
                            std::size_t frame_capacity) {
  return valid_profile(profile) &&
         make_modbus_read_request(profile.address, profile.function,
                                  profile.first_register,
                                  profile.register_count, frame,
                                  frame_capacity);
}

bool decode_md02_registers(const std::uint16_t* registers,
                           std::size_t register_count,
                           const Md02Profile& profile, float& temperature_c,
                           float& humidity_rh_pct) {
  if (!valid_profile(profile) || register_count != profile.register_count) {
    return false;
  }
  return decode_temperature_humidity(registers, profile, temperature_c,
                                     humidity_rh_pct);
}

bool decode_md02_response(const std::uint8_t* frame, std::size_t frame_length,
                          const Md02Profile& profile, float& temperature_c,
                          float& humidity_rh_pct) {
  if (!valid_profile(profile)) return false;
  std::uint16_t registers[2]{};
  return decode_modbus_read_response(
             profile.address, profile.function, profile.register_count, frame,
             frame_length, registers, sizeof(registers) / sizeof(registers[0])) &&
         decode_md02_registers(registers, profile.register_count, profile,
                               temperature_c, humidity_rh_pct);
}

}  // namespace polyhouse
