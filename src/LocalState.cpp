#include "LocalApp.h"

#include <cmath>

#include "ClimateConfig.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace polyhouse {
namespace {

constexpr TickType_t kStateLockTimeout = pdMS_TO_TICKS(25);

SemaphoreHandle_t g_state_mutex = nullptr;
LocalState g_state;

bool valid_environment(float temperature_c, float humidity_rh_pct) {
  return std::isfinite(temperature_c) && std::isfinite(humidity_rh_pct) &&
         temperature_c >= -40.0f && temperature_c <= 85.0f &&
         humidity_rh_pct >= 0.0f && humidity_rh_pct <= 100.0f;
}

bool valid_setpoints(float temperature_c, float humidity_rh_pct) {
  return valid_climate_setpoints(temperature_c, humidity_rh_pct);
}

}  // namespace

bool initialize_local_state() {
  if (g_state_mutex) return true;
  g_state_mutex = xSemaphoreCreateMutex();
  return g_state_mutex != nullptr;
}

bool read_local_state(LocalState& state) {
  if (!g_state_mutex ||
      xSemaphoreTake(g_state_mutex, kStateLockTimeout) != pdTRUE) {
    return false;
  }
  state = g_state;
  xSemaphoreGive(g_state_mutex);
  return true;
}

bool update_local_setpoints(float temperature_c, float humidity_rh_pct) {
  if (!valid_setpoints(temperature_c, humidity_rh_pct) || !g_state_mutex ||
      xSemaphoreTake(g_state_mutex, kStateLockTimeout) != pdTRUE) {
    return false;
  }
  g_state.temperature_setpoint_c = temperature_c;
  g_state.humidity_setpoint_rh_pct = humidity_rh_pct;
  ++g_state.setpoint_revision;
  xSemaphoreGive(g_state_mutex);
  return true;
}

bool update_local_control_demand(float cooling_pct, float humidification_pct,
                                 uint32_t expected_setpoint_revision) {
  if (!std::isfinite(cooling_pct) || !std::isfinite(humidification_pct) ||
      cooling_pct < 0.0f || cooling_pct > 100.0f ||
      humidification_pct < 0.0f || humidification_pct > 100.0f ||
      !g_state_mutex ||
      xSemaphoreTake(g_state_mutex, kStateLockTimeout) != pdTRUE) {
    return false;
  }
  if (g_state.setpoint_revision != expected_setpoint_revision) {
    xSemaphoreGive(g_state_mutex);
    return false;
  }
  g_state.cooling_demand_pct = cooling_pct;
  g_state.humidification_demand_pct = humidification_pct;
  xSemaphoreGive(g_state_mutex);
  return true;
}

bool publish_environment_readings(float temperature_c, float humidity_rh_pct,
                                  bool valid) {
  if (!g_state_mutex ||
      xSemaphoreTake(g_state_mutex, kStateLockTimeout) != pdTRUE) {
    return false;
  }
  g_state.environment_valid =
      valid && valid_environment(temperature_c, humidity_rh_pct);
  if (g_state.environment_valid) {
    g_state.temperature_c = temperature_c;
    g_state.humidity_rh_pct = humidity_rh_pct;
    g_state.environment_received_at_us = esp_timer_get_time();
  } else {
    ++g_state.sensor_error_count;
  }
  xSemaphoreGive(g_state_mutex);
  return true;
}

void publish_energy_readings(float voltage_v, float current_a, float power_w,
                             float energy_kwh, bool valid) {
  if (!g_state_mutex ||
      xSemaphoreTake(g_state_mutex, kStateLockTimeout) != pdTRUE) {
    return;
  }
  g_state.energy_valid =
      valid && std::isfinite(voltage_v) && std::isfinite(current_a) &&
      std::isfinite(power_w) && std::isfinite(energy_kwh) && voltage_v >= 0.0f &&
      energy_kwh >= 0.0f;
  if (g_state.energy_valid) {
    g_state.voltage_v = voltage_v;
    g_state.current_a = current_a;
    g_state.power_w = power_w;
    g_state.energy_kwh = energy_kwh;
  }
  xSemaphoreGive(g_state_mutex);
}

}  // namespace polyhouse
