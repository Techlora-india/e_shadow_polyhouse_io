#include "ClimateControl.h"

#include <cmath>

namespace polyhouse {
namespace {

constexpr int64_t kSensorFreshnessLimitUs = 10000000;
constexpr float kInitialSampleSeconds = 2.0f;

}  // namespace

ClimateControl::ClimateControl()
    : cooling_config_{12.0f, 0.05f, 0.0f, 0.0f, 100.0f, 0.5f, 2.0f},
      humidity_config_{5.0f, 0.02f, 0.0f, 0.0f, 100.0f, 2.0f, 0.0f},
      cooling_(cooling_config_),
      humidifying_(humidity_config_) {}

void ClimateControl::reset() {
  cooling_.reset();
  humidifying_.reset();
  previous_update_us_ = 0;
}

bool ClimateControl::update(const LocalState& state, int64_t now_us,
                            float& cooling_pct, float& humidification_pct) {
  cooling_pct = 0.0f;
  humidification_pct = 0.0f;
  if (!state.environment_valid || state.environment_received_at_us <= 0 ||
      now_us < state.environment_received_at_us ||
      now_us - state.environment_received_at_us > kSensorFreshnessLimitUs ||
      !std::isfinite(state.temperature_c) ||
      !std::isfinite(state.humidity_rh_pct) ||
      !std::isfinite(state.temperature_setpoint_c) ||
      !std::isfinite(state.humidity_setpoint_rh_pct)) {
    reset();
    return false;
  }

  if (state.setpoint_revision != setpoint_revision_) {
    cooling_.reset();
    humidifying_.reset();
    setpoint_revision_ = state.setpoint_revision;
  }

  float dt_seconds = kInitialSampleSeconds;
  if (previous_update_us_ > 0) {
    dt_seconds = static_cast<float>(now_us - previous_update_us_) / 1000000.0f;
  }
  previous_update_us_ = now_us;

  const float cooling_error =
      state.temperature_c - state.temperature_setpoint_c;
  if (cooling_error > cooling_config_.deadband &&
      !cooling_.update(cooling_error, state.temperature_c, dt_seconds,
                       cooling_pct)) {
    cooling_pct = 0.0f;
  } else if (cooling_error <= cooling_config_.deadband) {
    cooling_.reset();
  }

  const float humidity_error =
      state.humidity_setpoint_rh_pct - state.humidity_rh_pct;
  if (humidity_error > humidity_config_.deadband &&
      !humidifying_.update(humidity_error, state.humidity_rh_pct, dt_seconds,
                           humidification_pct)) {
    humidification_pct = 0.0f;
  } else if (humidity_error <= humidity_config_.deadband) {
    humidifying_.reset();
  }
  return true;
}

}  // namespace polyhouse
