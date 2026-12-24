#include "ClimateControl.h"
#include "ControlCore.h"
#include "DwinDisplay.h"
#include "DwinDisplayConfig.h"
#include "DwinProtocol.h"
#include "EnergyMeterProtocol.h"
#include "Md02Protocol.h"
#include "SetpointCommand.h"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <cstring>

using polyhouse::PidConfig;
using polyhouse::PidController;

namespace {

void store_big_endian_float(std::uint16_t* registers, float value) {
  std::uint32_t bits = 0;
  std::memcpy(&bits, &value, sizeof(bits));
  registers[0] = static_cast<std::uint16_t>(bits >> 16U);
  registers[1] = static_cast<std::uint16_t>(bits & 0xFFFFU);
}

}  // namespace

int main() {
  float parsed_temperature = 0.0f;
  float parsed_humidity = 0.0f;
  assert(polyhouse::parse_setpoint_command("T 35 H 60", parsed_temperature,
                                           parsed_humidity));
  assert(parsed_temperature == 35.0f && parsed_humidity == 60.0f);
  assert(polyhouse::parse_setpoint_command(" h 61.5  t 20.5 ",
                                           parsed_temperature,
                                           parsed_humidity));
  assert(parsed_temperature == 20.5f && parsed_humidity == 61.5f);
  assert(!polyhouse::parse_setpoint_command("T 35 H nan", parsed_temperature,
                                            parsed_humidity));
  assert(!polyhouse::parse_setpoint_command("T 35 T 30", parsed_temperature,
                                            parsed_humidity));
  assert(!polyhouse::parse_setpoint_command("T 35 H 60 extra",
                                            parsed_temperature,
                                            parsed_humidity));

  std::uint8_t meter_request[8]{};
  assert(polyhouse::make_modbus_read_request(5, 0x04, 0x0034, 20,
                                             meter_request,
                                             sizeof(meter_request)));
  assert(meter_request[0] == 5 && meter_request[1] == 0x04);
  assert(meter_request[2] == 0 && meter_request[3] == 0x34);
  assert(meter_request[4] == 0 && meter_request[5] == 20);
  const std::uint16_t meter_request_crc =
      polyhouse::modbus_crc16(meter_request, 6);
  assert(meter_request[6] == (meter_request_crc & 0xFFU));
  assert(meter_request[7] == (meter_request_crc >> 8U));
  assert(!polyhouse::make_modbus_read_request(5, 0x06, 0x0034, 20,
                                              meter_request,
                                              sizeof(meter_request)));

  std::uint16_t meter_vi[12]{};
  std::uint16_t meter_power[20]{};
  std::uint16_t meter_energy[2]{};
  store_big_endian_float(meter_vi, 230.0f);
  store_big_endian_float(meter_vi + 2, 231.0f);
  store_big_endian_float(meter_vi + 4, 229.0f);
  store_big_endian_float(meter_vi + 6, 12.5f);
  store_big_endian_float(meter_vi + 8, 13.5f);
  store_big_endian_float(meter_vi + 10, 11.5f);
  store_big_endian_float(meter_power, 12500.0f);
  store_big_endian_float(meter_power + 10, 0.95f);
  store_big_endian_float(meter_power + 18, 50.0f);
  store_big_endian_float(meter_energy, 123.5f);
  polyhouse::EnergyMeterReadings meter_readings{};
  assert(polyhouse::decode_energy_meter_registers(
      meter_vi, 12, meter_power, 20, meter_energy, 2, meter_readings));
  assert(std::fabs(meter_readings.voltage_l1_v - 230.0f) < 0.01f);
  assert(std::fabs(meter_readings.current_l3_a - 11.5f) < 0.01f);
  assert(std::fabs(meter_readings.total_active_power_kw - 12.5f) < 0.01f);
  assert(std::fabs(meter_readings.total_power_factor - 0.95f) < 0.01f);
  assert(std::fabs(meter_readings.frequency_hz - 50.0f) < 0.01f);
  assert(std::fabs(meter_readings.total_active_energy_kwh - 123.5f) < 0.01f);

  assert(polyhouse::modbus_crc16(nullptr, 1) == 0);
  const std::uint8_t crc_vector[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  assert(polyhouse::modbus_crc16(crc_vector, sizeof(crc_vector)) == 0x4B37);

  const polyhouse::Md02Profile profile{2, 0x04, 0x0001, 2, 0.1f, 0.1f};
  std::uint8_t request[8]{};
  assert(polyhouse::make_md02_read_request(profile, request, sizeof(request)));
  const std::uint8_t expected_request[] = {0x02, 0x04, 0x00, 0x01,
                                           0x00, 0x02, 0x20, 0x39};
  for (std::size_t i = 0; i < sizeof(request); ++i) {
    assert(request[i] == expected_request[i]);
  }

  std::uint8_t response[] = {0x02, 0x04, 0x04, 0xFF, 0x9C,
                             0x02, 0x58, 0x00, 0x00};
  const std::uint16_t response_crc =
      polyhouse::modbus_crc16(response, sizeof(response) - 2);
  response[7] = static_cast<std::uint8_t>(response_crc & 0xFFU);
  response[8] = static_cast<std::uint8_t>(response_crc >> 8U);
  float temperature = 0.0f;
  float humidity = 0.0f;
  assert(polyhouse::decode_md02_response(response, sizeof(response), profile,
                                         temperature, humidity));
  assert(std::fabs(temperature - -10.0f) < 0.001f);
  assert(std::fabs(humidity - 60.0f) < 0.001f);

  response[7] ^= 0x01U;
  assert(!polyhouse::decode_md02_response(response, sizeof(response), profile,
                                          temperature, humidity));
  response[7] ^= 0x01U;
  response[0] = 3;
  assert(!polyhouse::decode_md02_response(response, sizeof(response), profile,
                                          temperature, humidity));
  response[0] = 2;
  response[4] = 0x00;
  response[5] = 0x03;
  response[6] = 0xF2;
  const std::uint16_t invalid_range_crc =
      polyhouse::modbus_crc16(response, sizeof(response) - 2);
  response[7] = static_cast<std::uint8_t>(invalid_range_crc & 0xFFU);
  response[8] = static_cast<std::uint8_t>(invalid_range_crc >> 8U);
  assert(!polyhouse::decode_md02_response(response, sizeof(response), profile,
                                          temperature, humidity));

  std::uint8_t dwin_frames[40]{};
  assert(polyhouse::make_dwin_write_u16(0x2000, 55, dwin_frames,
                                        sizeof(dwin_frames)) == 8);
  const std::uint8_t humidity_frame[] = {
      0x5A, 0xA5, 0x05, 0x82, 0x20, 0x00, 0x00, 0x37};
  assert(std::memcmp(dwin_frames, humidity_frame, sizeof(humidity_frame)) == 0);

  const char test_text[] = "TEST";
  assert(polyhouse::make_dwin_write_text(0x3000, test_text, 4, 16,
                                         dwin_frames, sizeof(dwin_frames)) == 12);
  const std::uint8_t text_frame[] = {
      0x5A, 0xA5, 0x09, 0x82, 0x30, 0x00, 0x54, 0x45, 0x53, 0x54, 0xFF, 0xFF};
  assert(std::memcmp(dwin_frames, text_frame, sizeof(text_frame)) == 0);
  assert(polyhouse::make_dwin_write_text(0x3000, test_text, 4, 3,
                                         dwin_frames, sizeof(dwin_frames)) == 0);
  const char invalid_text[] = {'O', '\n'};
  assert(polyhouse::make_dwin_write_text(0x3000, invalid_text, 2, 16,
                                         dwin_frames, sizeof(dwin_frames)) == 0);

  polyhouse::LocalState local_state;
  local_state.environment_valid = true;
  local_state.environment_received_at_us = 1000000;
  local_state.temperature_c = 26.0f;
  local_state.humidity_rh_pct = 55.0f;
  const std::size_t telemetry_length = polyhouse::make_dwin_telemetry(
      local_state, true, dwin_frames, sizeof(dwin_frames));
  assert(telemetry_length == 26);
  assert(std::memcmp(dwin_frames, humidity_frame, sizeof(humidity_frame)) == 0);
  const std::uint8_t temperature_frame[] = {
      0x5A, 0xA5, 0x05, 0x82, 0x20, 0x02, 0x00, 0x1A};
  assert(std::memcmp(dwin_frames + 8, temperature_frame,
                     sizeof(temperature_frame)) == 0);
  const char sensor_error[] = "SENSOR ERROR";
  assert(polyhouse::make_dwin_telemetry(local_state, false, dwin_frames,
                                        sizeof(dwin_frames)) == 20);
  assert(dwin_frames[2] == 0x11);
  assert(std::memcmp(dwin_frames + 6, sensor_error,
                     sizeof(sensor_error) - 1) == 0);

  polyhouse::ClimateControl climate;
  local_state.environment_received_at_us = 1000000;
  local_state.temperature_c = 27.0f;
  local_state.humidity_rh_pct = 60.0f;
  local_state.temperature_setpoint_c = 25.0f;
  local_state.humidity_setpoint_rh_pct = 70.0f;
  local_state.setpoint_revision = 1;
  float cooling_pct = 0.0f;
  float humidification_pct = 0.0f;
  assert(climate.update(local_state, 3000000, cooling_pct,
                        humidification_pct));
  assert(cooling_pct > 0.0f && cooling_pct <= 100.0f);
  assert(humidification_pct > 0.0f && humidification_pct <= 100.0f);

  local_state.temperature_c = 25.0f;
  local_state.humidity_rh_pct = 75.0f;
  local_state.environment_received_at_us = 3000000;
  assert(climate.update(local_state, 5000000, cooling_pct,
                        humidification_pct));
  assert(cooling_pct == 0.0f && humidification_pct == 0.0f);

  local_state.environment_received_at_us = 1000000;
  assert(!climate.update(local_state, 12000000, cooling_pct,
                         humidification_pct));
  assert(cooling_pct == 0.0f && humidification_pct == 0.0f);

  const PidConfig proportional{10.0f, 0.0f, 0.0f, 0.0f, 100.0f, 0.0f, 0.0f};
  PidController cooling(proportional);
  PidController humidifying(proportional);
  float output = -1.0f;

  assert(cooling.update(2.0f, 28.0f, 1.0f, output));
  assert(output > 0.0f);
  assert(cooling.update(-2.0f, 22.0f, 1.0f, output));
  assert(output == 0.0f);

  assert(humidifying.update(3.0f, 57.0f, 1.0f, output));
  assert(output > 0.0f);
  assert(humidifying.update(-3.0f, 63.0f, 1.0f, output));
  assert(output == 0.0f);

  const PidConfig derivative{0.0f, 0.0f, 2.0f, 0.0f, 100.0f, 0.0f, 0.0f};
  PidController derivative_cooling(derivative);
  assert(derivative_cooling.update(0.0f, 20.0f, 1.0f, output));
  assert(derivative_cooling.update(0.0f, 19.0f, 1.0f, output));
  assert(output > 0.0f);

  const PidConfig integral{0.0f, 1.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f};
  PidController bounded(integral);
  for (int i = 0; i < 100; ++i) {
    assert(bounded.update(5.0f, 20.0f, 1.0f, output));
  }
  assert(output == 10.0f);
  assert(bounded.update(-1.0f, 20.0f, 1.0f, output));
  assert(output < 10.0f);

  assert(!bounded.update(1.0f, 20.0f, 0.0f, output));
  assert(output == 0.0f);
  assert(!bounded.update(std::numeric_limits<float>::quiet_NaN(), 20.0f,
                         1.0f, output));
  assert(output == 0.0f);

  const PidConfig invalid_config{1.0f, 0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f};
  assert(!PidController(invalid_config).update(1.0f, 0.0f, 1.0f, output));
  return 0;
}