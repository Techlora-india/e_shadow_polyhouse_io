#pragma once

namespace polyhouse {

struct PidConfig {
  float kp;
  float ki;
  float kd;
  float minimum;
  float maximum;
  float deadband;
  float derivative_filter_seconds;
};

class PidController {
 public:
  explicit PidController(const PidConfig& config);

  bool update(float error, float measured_value, float dt_seconds, float& output);
  void reset();
  bool config_valid() const;

 private:
  PidConfig config_;
  float integral_ = 0.0f;
  float filtered_measurement_rate_ = 0.0f;
  float previous_measurement_ = 0.0f;
  bool has_previous_measurement_ = false;
};

}  // namespace polyhouse