#include "SerialDebug.h"

#include <cctype>
#include <cstdio>

#include "ClimateConfig.h"
#include "EnergyMeterConfig.h"
#include "LocalApp.h"
#include "Md02DeviceConfig.h"
#include "SdCardService.h"
#include "SetpointCommand.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace polyhouse {
namespace {

constexpr char kTag[] = "serial_debug";
constexpr uint32_t kLogPeriodMs = 5000;
constexpr std::size_t kCommandCapacity = 96;
constexpr int64_t kSensorFreshnessLimitUs = 10000000;

void process_command(const char* line) {
  float temperature_c = 0.0f;
  float humidity_rh_pct = 0.0f;
  if (!parse_setpoint_command(line, temperature_c, humidity_rh_pct)) {
    ESP_LOGW(kTag, "Invalid command. Enter: T 35 H 60");
    return;
  }
  if (!valid_climate_setpoints(temperature_c, humidity_rh_pct)) {
    ESP_LOGW(kTag,
             "Setpoints out of range (temperature 5-45 C, humidity 20-95 %%RH)");
    return;
  }

  const esp_err_t result =
      save_climate_setpoints(temperature_c, humidity_rh_pct);
  if (result != ESP_OK) {
    ESP_LOGE(kTag, "Setpoint save failed: %s", esp_err_to_name(result));
    return;
  }
  ESP_LOGI(kTag, "Setpoints saved: temperature=%.1f C humidity=%.1f %%RH",
           temperature_c, humidity_rh_pct);
}

void serial_input_task(void*) {
  char line[kCommandCapacity];
  std::size_t length = 0;
  bool overflow = false;

  for (;;) {
    const int character = std::getchar();
    if (character == EOF) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }

    if (character == '\r') continue;
    if (character == '\n') {
      putchar('\n');
      if (overflow) {
        ESP_LOGW(kTag, "Command too long; maximum is %u characters",
                 static_cast<unsigned>(kCommandCapacity - 1));
      } else {
        line[length] = '\0';
        process_command(line);
      }
      length = 0;
      overflow = false;
      continue;
    }

    if (character == '\b' || character == 0x7F) {
      if (length > 0) --length;
      continue;
    }
    if (!std::isprint(static_cast<unsigned char>(character))) continue;
    if (length + 1 < sizeof(line)) {
      line[length++] = static_cast<char>(character);
    } else {
      overflow = true;
    }
  }
}

void diagnostics_task(void*) {
  TickType_t last_wake = xTaskGetTickCount();
  for (;;) {
    LocalState state;
    if (!read_local_state(state)) {
      ESP_LOGW(kTag, "State snapshot unavailable");
    } else {
      const int64_t now_us = esp_timer_get_time();
      const bool has_sample = state.environment_received_at_us > 0 &&
                              now_us >= state.environment_received_at_us;
      const int64_t age_ms =
          has_sample ? (now_us - state.environment_received_at_us) / 1000 : -1;
      const bool fresh = state.environment_valid && has_sample &&
                         now_us - state.environment_received_at_us <=
                             kSensorFreshnessLimitUs;

      ESP_LOGI(kTag,
               "MD02 id=%u FC=0x%02X regs=0x%04X-0x%04X baud=%u status=%s "
               "T=%.2f C RH=%.2f %%RH age=%lld ms errors=%lu",
               static_cast<unsigned>(kEnvironmentSensorProfile.address),
               static_cast<unsigned>(kEnvironmentSensorProfile.function),
               static_cast<unsigned>(kEnvironmentSensorProfile.first_register),
               static_cast<unsigned>(kEnvironmentSensorProfile.first_register +
                                     kEnvironmentSensorProfile.register_count - 1),
               static_cast<unsigned>(kEnvironmentSensorBaud),
               fresh ? "FRESH" : "INVALID/STALE", state.temperature_c,
               state.humidity_rh_pct, static_cast<long long>(age_ms),
               static_cast<unsigned long>(state.sensor_error_count));

      if (state.energy_valid) {
        ESP_LOGI(kTag,
                 "ENERGY status=VALID V=%.2f V I=%.3f A P=%.2f W total=%.3f kWh",
                 state.voltage_v, state.current_a, state.power_w,
                 state.energy_kwh);
      } else {
        ESP_LOGI(kTag,
                 "ENERGY profile=%s candidate_slave=%u "
                 "(debug readings are logged separately; not used by control)",
                 kEnergyMeterProfileVerified ? "VERIFIED" : "UNVERIFIED",
                 static_cast<unsigned>(kEnergyMeterAddress));
      }
      SdCardStatus sd_status;
      if (read_sd_card_status(sd_status)) {
        ESP_LOGI(kTag,
                 "SD_SPI status=%s size=%llu bytes free=%llu bytes writes=%lu "
                 "last_error=%s",
                 sd_status.mounted ? "MOUNTED" : "NOT_MOUNTED",
                 static_cast<unsigned long long>(sd_status.total_bytes),
                 static_cast<unsigned long long>(sd_status.free_bytes),
                 static_cast<unsigned long>(sd_status.write_error_count),
                 esp_err_to_name(static_cast<esp_err_t>(sd_status.last_error)));
      } else {
        ESP_LOGW(kTag, "SD_SPI status snapshot unavailable");
      }
      ESP_LOGI(kTag, "SETPOINTS T=%.1f C H=%.1f %%RH demands cooling=%.1f%% "
                     "humidification=%.1f%%",
               state.temperature_setpoint_c, state.humidity_setpoint_rh_pct,
               state.cooling_demand_pct, state.humidification_demand_pct);
    }
    vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(kLogPeriodMs));
  }
}

}  // namespace

esp_err_t start_serial_debug_service() {
  const BaseType_t input_result =
      xTaskCreate(serial_input_task, "serial_input", 3072, nullptr, 3, nullptr);
  if (input_result != pdPASS) return ESP_ERR_NO_MEM;

  const BaseType_t diagnostics_result =
      xTaskCreate(diagnostics_task, "serial_diagnostics", 4096, nullptr, 2,
                  nullptr);
  if (diagnostics_result != pdPASS) return ESP_ERR_NO_MEM;

  ESP_LOGI(kTag,
           "Console ready at 115200 baud. Set targets with: T 35 H 60");
  return ESP_OK;
}

}  // namespace polyhouse
