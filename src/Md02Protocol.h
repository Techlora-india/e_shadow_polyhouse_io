#pragma once

#include <cstddef>
#include <cstdint>

namespace polyhouse {

struct Md02Profile {
  std::uint8_t address;
  std::uint8_t function;
  std::uint16_t first_register;
  std::uint8_t register_count;
  float temperature_scale;
  float humidity_scale;
};

std::uint16_t modbus_crc16(const std::uint8_t* data, std::size_t length);
bool make_modbus_read_request(std::uint8_t address, std::uint8_t function,
                              std::uint16_t first_register,
                              std::uint16_t register_count,
                              std::uint8_t* frame, std::size_t frame_capacity);
bool decode_modbus_read_response(std::uint8_t address, std::uint8_t function,
                                 std::uint16_t register_count,
                                 const std::uint8_t* frame,
                                 std::size_t frame_length,
                                 std::uint16_t* registers,
                                 std::size_t register_capacity);
bool make_md02_read_request(const Md02Profile& profile, std::uint8_t* frame,
                            std::size_t frame_capacity);
bool decode_md02_registers(const std::uint16_t* registers,
                           std::size_t register_count,
                           const Md02Profile& profile, float& temperature_c,
                           float& humidity_rh_pct);
bool decode_md02_response(const std::uint8_t* frame, std::size_t frame_length,
                          const Md02Profile& profile, float& temperature_c,
                          float& humidity_rh_pct);

}  // namespace polyhouse
