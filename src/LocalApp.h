#pragma once

namespace polyhouse {

void publish_environment_readings(float temperature_c, float humidity_rh_pct,
                                  bool valid);
void publish_energy_readings(float voltage_v, float current_a, float power_w,
                             float energy_kwh, bool valid);

}  // namespace polyhouse