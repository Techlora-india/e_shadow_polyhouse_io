#pragma once

#include <cstdint>

namespace polyhouse {

struct LocalState {
  float temperature_setpoint_c = 25.0f;
  float humidity_setpoint_rh_pct = 70.0f;
  float temperature_c = 0.0f;
  float humidity_rh_pct = 0.0f;
  float voltage_v = 0.0f;
  float current_a = 0.0f;
  float power_w = 0.0f;
  float energy_kwh = 0.0f;
  float cooling_demand_pct = 0.0f;
  float humidification_demand_pct = 0.0f;
  bool environment_valid = false;
  int64_t environment_received_at_us = 0;
  uint32_t sensor_error_count = 0;
  uint32_t setpoint_revision = 0;
  bool energy_valid = false;
};

bool initialize_local_state();
bool read_local_state(LocalState& state);
bool update_local_setpoints(float temperature_c, float humidity_rh_pct);
bool update_local_control_demand(float cooling_pct, float humidification_pct,
                                 uint32_t expected_setpoint_revision);
bool publish_environment_readings(float temperature_c, float humidity_rh_pct,
                                  bool valid);
void publish_energy_readings(float voltage_v, float current_a, float power_w,
                             float energy_kwh, bool valid);

}  // namespace polyhouse