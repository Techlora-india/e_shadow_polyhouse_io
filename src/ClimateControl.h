#pragma once

#include <cstdint>

#include "ControlCore.h"
#include "LocalApp.h"

namespace polyhouse {

class ClimateControl {
 public:
  ClimateControl();
  void reset();
  bool update(const LocalState& state, int64_t now_us, float& cooling_pct,
              float& humidification_pct);

 private:
  PidConfig cooling_config_;
  PidConfig humidity_config_;
  PidController cooling_;
  PidController humidifying_;
  uint32_t setpoint_revision_ = 0;
  int64_t previous_update_us_ = 0;
};

}  // namespace polyhouse
