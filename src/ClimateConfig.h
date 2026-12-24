#pragma once

#include "esp_err.h"

namespace polyhouse {

constexpr float kDefaultTemperatureSetpointC = 25.0f;
constexpr float kDefaultHumiditySetpointPct = 70.0f;
constexpr float kMinimumTemperatureSetpointC = 5.0f;
constexpr float kMaximumTemperatureSetpointC = 45.0f;
constexpr float kMinimumHumiditySetpointPct = 20.0f;
constexpr float kMaximumHumiditySetpointPct = 95.0f;

bool valid_climate_setpoints(float temperature_c, float humidity_rh_pct);
esp_err_t initialize_climate_config();
esp_err_t save_climate_setpoints(float temperature_c, float humidity_rh_pct);

}  // namespace polyhouse
