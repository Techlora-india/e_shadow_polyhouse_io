#include "Md02Sensor.h"

#include "BoardConfig.h"
#include "EnergyMeterConfig.h"
#include "EnergyMeterProtocol.h"
#include "LocalApp.h"
#include "Md02DeviceConfig.h"
#include "Md02Protocol.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "md02";
constexpr int kRxBufferSize = 256;
constexpr uint32_t kUartTxTimeoutMs = 100;
constexpr uint32_t kUartRetryDelayMs = 5000;
constexpr int64_t kMicrosecondsPerMillisecond = 1000;

bool configure_uart() {
  uart_config_t config{};
  config.baud_rate = kEnvironmentSensorBaud;
  config.data_bits = UART_DATA_8_BITS;
  config.parity = UART_PARITY_DISABLE;
  config.stop_bits = UART_STOP_BITS_1;
  config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  config.rx_flow_ctrl_thresh = 0;
  config.source_clk = UART_SCLK_DEFAULT;
  config.rx_glitch_filt_thresh = 0;
  esp_err_t result = uart_param_config(board::kEnvironmentUart, &config);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "UART configuration failed: %s", esp_err_to_name(result));
    return false;
  }

  result = uart_set_pin(board::kEnvironmentUart, board::kEnvironmentTxGpio,
                        board::kEnvironmentRxGpio, UART_PIN_NO_CHANGE,
                        UART_PIN_NO_CHANGE);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "UART pin configuration failed: %s",
             esp_err_to_name(result));
    return false;
  }

  result = uart_driver_install(board::kEnvironmentUart, kRxBufferSize, 0, 0,
                               nullptr, 0);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "UART driver installation failed: %s",
             esp_err_to_name(result));
    return false;
  }

  ESP_LOGI(kTag,
           "RS-485 ready UART%d GPIO%d/GPIO%d at %d 8N1; MD02 id=%u, "
           "energy candidate id=%u (unverified)",
           static_cast<int>(board::kEnvironmentUart),
           board::kEnvironmentTxGpio, board::kEnvironmentRxGpio,
           kEnvironmentSensorBaud,
           static_cast<unsigned>(kEnvironmentSensorProfile.address),
           static_cast<unsigned>(kEnergyMeterAddress));
  return true;
}

bool read_exact_until(uint8_t* data, size_t length, int64_t deadline_us) {
  size_t offset = 0;
  while (offset < length) {
    const int64_t remaining_us = deadline_us - esp_timer_get_time();
    if (remaining_us <= 0) return false;

    TickType_t timeout_ticks =
        pdMS_TO_TICKS(static_cast<uint32_t>((remaining_us + 999) / 1000));
    if (timeout_ticks == 0) timeout_ticks = 1;
    const int received = uart_read_bytes(
        board::kEnvironmentUart, data + offset, length - offset, timeout_ticks);
    if (received <= 0) return false;
    offset += static_cast<size_t>(received);
  }
  return true;
}

bool read_modbus_registers(std::uint8_t address, std::uint8_t function,
                           std::uint16_t first_register,
                           std::uint16_t register_count,
                           std::uint16_t* registers,
                           std::size_t register_capacity) {
  std::uint8_t request[8]{};
  if (!make_modbus_read_request(address, function, first_register,
                                register_count, request, sizeof(request)) ||
      !registers || register_capacity < register_count) {
    ESP_LOGE(kTag, "Invalid Modbus read profile");
    return false;
  }

  vTaskDelay(pdMS_TO_TICKS(5));
  const esp_err_t flush_result =
      uart_flush_input(board::kEnvironmentUart);
  if (flush_result != ESP_OK) {
    ESP_LOGW(kTag, "Could not clear stale UART input: %s",
             esp_err_to_name(flush_result));
    return false;
  }

  const int written = uart_write_bytes(
      board::kEnvironmentUart, reinterpret_cast<const char*>(request),
      sizeof(request));
  if (written != static_cast<int>(sizeof(request))) {
    ESP_LOGW(kTag, "Incomplete Modbus request (%d/%u bytes)", written,
             static_cast<unsigned>(sizeof(request)));
    return false;
  }

  if (uart_wait_tx_done(board::kEnvironmentUart,
                        pdMS_TO_TICKS(kUartTxTimeoutMs)) != ESP_OK) {
    ESP_LOGW(kTag, "Modbus request transmit timed out");
    return false;
  }

  const int64_t deadline_us =
      esp_timer_get_time() +
      static_cast<int64_t>(kEnvironmentResponseTimeoutMs) * 1000;
  uint8_t response[256]{};
  if (!read_exact_until(response, 3, deadline_us)) {
    ESP_LOGW(kTag, "Modbus response header timed out");
    return false;
  }

  if (response[0] != address) {
    ESP_LOGW(kTag, "Modbus response address mismatch (got %u expected %u)",
             static_cast<unsigned>(response[0]),
             static_cast<unsigned>(address));
    return false;
  }

  if (response[1] == static_cast<std::uint8_t>(function | 0x80U)) {
    if (!read_exact_until(response + 3, 2, deadline_us)) {
      ESP_LOGW(kTag, "Modbus exception frame truncated");
      return false;
    }
    const std::uint16_t received_crc =
        static_cast<std::uint16_t>(response[3]) |
        (static_cast<std::uint16_t>(response[4]) << 8U);
    if (received_crc != modbus_crc16(response, 3)) {
      ESP_LOGW(kTag, "Modbus exception frame CRC mismatch");
    } else {
      ESP_LOGW(kTag, "Modbus exception id=%u function=0x%02X code=0x%02X",
               static_cast<unsigned>(address),
               static_cast<unsigned>(response[1]),
               static_cast<unsigned>(response[2]));
    }
    return false;
  }

  const std::size_t expected_byte_count =
      static_cast<std::size_t>(register_count) * 2U;
  if (response[1] != function || response[2] != expected_byte_count) {
    ESP_LOGW(kTag, "Unexpected Modbus function/byte count for id=%u",
             static_cast<unsigned>(address));
    return false;
  }

  const std::size_t response_length = 5U + expected_byte_count;
  if (response_length > sizeof(response) ||
      !read_exact_until(response + 3, response_length - 3, deadline_us)) {
    ESP_LOGW(kTag, "Modbus response body timed out");
    return false;
  }

  if (!decode_modbus_read_response(address, function, register_count, response,
                                   response_length, registers,
                                   register_capacity)) {
    ESP_LOGW(kTag, "Modbus response rejected (function/CRC/length)");
    return false;
  }
  return true;
}

bool read_sensor(float& temperature_c, float& humidity_rh_pct) {
  std::uint16_t registers[2]{};
  if (!read_modbus_registers(
          kEnvironmentSensorProfile.address, kEnvironmentSensorProfile.function,
          kEnvironmentSensorProfile.first_register,
          kEnvironmentSensorProfile.register_count, registers,
          sizeof(registers) / sizeof(registers[0]))) {
    return false;
  }
  if (!decode_md02_registers(registers, kEnvironmentSensorProfile.register_count,
                             kEnvironmentSensorProfile, temperature_c,
                             humidity_rh_pct)) {
    ESP_LOGW(kTag, "MD02 registers rejected (scale/range)");
    return false;
  }
  return true;
}

bool read_energy_meter(EnergyMeterReadings& readings) {
  std::uint16_t voltage_current_registers[kEnergyMeterVoltageCurrentCount]{};
  std::uint16_t power_registers[kEnergyMeterPowerCount]{};
  std::uint16_t total_kwh_registers[kEnergyMeterTotalKwhCount]{};

  if (!read_modbus_registers(
          kEnergyMeterAddress, kEnergyMeterFunction,
          kEnergyMeterVoltageCurrentRegister, kEnergyMeterVoltageCurrentCount,
          voltage_current_registers,
          sizeof(voltage_current_registers) /
              sizeof(voltage_current_registers[0])) ||
      !read_modbus_registers(kEnergyMeterAddress, kEnergyMeterFunction,
                             kEnergyMeterPowerRegister, kEnergyMeterPowerCount,
                             power_registers,
                             sizeof(power_registers) /
                                 sizeof(power_registers[0])) ||
      !read_modbus_registers(
          kEnergyMeterAddress, kEnergyMeterFunction,
          kEnergyMeterTotalKwhRegister, kEnergyMeterTotalKwhCount,
          total_kwh_registers,
          sizeof(total_kwh_registers) / sizeof(total_kwh_registers[0]))) {
    return false;
  }

  return decode_energy_meter_registers(
      voltage_current_registers, kEnergyMeterVoltageCurrentCount,
      power_registers, kEnergyMeterPowerCount, total_kwh_registers,
      kEnergyMeterTotalKwhCount, readings);
}

void sensor_task(void*) {
  TickType_t last_wake = xTaskGetTickCount();
  int64_t next_energy_poll_us =
      esp_timer_get_time() +
      static_cast<int64_t>(kEnergyMeterPollPeriodMs) *
          kMicrosecondsPerMillisecond;
  uint32_t energy_error_count = 0;
  bool uart_ready = false;

  for (;;) {
    if (!uart_ready) {
      uart_ready = configure_uart();
      if (!uart_ready) {
        if (!publish_environment_readings(0.0f, 0.0f, false)) {
          ESP_LOGW(kTag, "Could not publish UART fault: local state unavailable");
        }
        vTaskDelay(pdMS_TO_TICKS(kUartRetryDelayMs));
        continue;
      }
      last_wake = xTaskGetTickCount();
    }

    float temperature_c = 0.0f;
    float humidity_rh_pct = 0.0f;
    const bool valid = read_sensor(temperature_c, humidity_rh_pct);
    if (!publish_environment_readings(temperature_c, humidity_rh_pct, valid)) {
      ESP_LOGW(kTag, "Could not publish reading: local state unavailable");
    }

    const int64_t now_us = esp_timer_get_time();
    if (now_us >= next_energy_poll_us) {
      next_energy_poll_us =
          now_us + static_cast<int64_t>(kEnergyMeterPollPeriodMs) *
                       kMicrosecondsPerMillisecond;
      EnergyMeterReadings readings{};
      if (read_energy_meter(readings)) {
        ESP_LOGI(
            kTag,
            "ENERGY profile=%s id=%u baud=%u N81 V1=%.2f V "
            "V2=%.2f V V3=%.2f V I1=%.3f A I2=%.3f A I3=%.3f A "
            "P=%.3f kW PF=%.3f f=%.2f Hz total=%.3f kWh "
            "reactive_energy=UNMAPPED",
            kEnergyMeterProfileVerified ? "VERIFIED" : "UNVERIFIED",
            static_cast<unsigned>(kEnergyMeterAddress),
            static_cast<unsigned>(kEnvironmentSensorBaud),
            readings.voltage_l1_v, readings.voltage_l2_v,
            readings.voltage_l3_v, readings.current_l1_a,
            readings.current_l2_a, readings.current_l3_a,
            readings.total_active_power_kw, readings.total_power_factor,
            readings.frequency_hz, readings.total_active_energy_kwh);
      } else {
        ++energy_error_count;
        ESP_LOGW(kTag,
                 "ENERGY candidate id=%u poll failed; errors=%lu profile "
                 "remains UNVERIFIED",
                 static_cast<unsigned>(kEnergyMeterAddress),
                 static_cast<unsigned long>(energy_error_count));
      }
    }

    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(kEnvironmentPollPeriodMs));
  }
}

}  // namespace

esp_err_t start_md02_sensor_service() {
  const BaseType_t result =
      xTaskCreate(sensor_task, "md02_poll", 4096, nullptr, 5, nullptr);
  return result == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

}  // namespace polyhouse
