#include "ControlCore.h"

#include <cmath>

namespace polyhouse {
namespace {

bool finite(float value) {
  return std::isfinite(value);
}

}  // namespace

PidController::PidController(const PidConfig& config) : config_(config) {}

bool PidController::config_valid() const {
  return finite(config_.kp) && config_.kp >= 0.0f &&
         finite(config_.ki) && config_.ki >= 0.0f &&
         finite(config_.kd) && config_.kd >= 0.0f &&
         finite(config_.minimum) && finite(config_.maximum) &&
         config_.minimum < config_.maximum &&
         finite(config_.deadband) && config_.deadband >= 0.0f &&
         finite(config_.derivative_filter_seconds) &&
         config_.derivative_filter_seconds >= 0.0f;
}

bool PidController::update(float error, float measured_value, float dt_seconds,
                           float& output) {
  if (!config_valid() || !finite(error) || !finite(measured_value) ||
      !finite(dt_seconds) || dt_seconds < 0.1f || dt_seconds > 10.0f) {
    reset();
    output = config_.minimum;
    return false;
  }

  if (std::fabs(error) <= config_.deadband) error = 0.0f;

  float measurement_rate = 0.0f;
  if (has_previous_measurement_) {
    measurement_rate = (measured_value - previous_measurement_) / dt_seconds;
  }

  const float filter_time = config_.derivative_filter_seconds;
  const float filter_alpha = filter_time > 0.0f
                                 ? dt_seconds / (filter_time + dt_seconds)
                                 : 1.0f;
  filtered_measurement_rate_ +=
      filter_alpha * (measurement_rate - filtered_measurement_rate_);

  const float proposed_integral = integral_ + error * dt_seconds;
  const float derivative = -config_.kd * filtered_measurement_rate_;
  const float proposed_output = config_.kp * error +
                                config_.ki * proposed_integral + derivative;
  const bool unwinding_high = proposed_output > config_.maximum && error < 0.0f;
  const bool unwinding_low = proposed_output < config_.minimum && error > 0.0f;
  if ((proposed_output >= config_.minimum && proposed_output <= config_.maximum) ||
      unwinding_high || unwinding_low) {
    integral_ = proposed_integral;
  }

  const float raw_output = config_.kp * error + config_.ki * integral_ + derivative;
  output = raw_output < config_.minimum
               ? config_.minimum
               : (raw_output > config_.maximum ? config_.maximum : raw_output);

  previous_measurement_ = measured_value;
  has_previous_measurement_ = true;
  return true;
}

void PidController::reset() {
  integral_ = 0.0f;
  filtered_measurement_rate_ = 0.0f;
  previous_measurement_ = 0.0f;
  has_previous_measurement_ = false;
}

}  // namespace polyhouse