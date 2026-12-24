#pragma once

namespace polyhouse {

bool parse_setpoint_command(const char* line, float& temperature_c,
                            float& humidity_rh_pct);

}  // namespace polyhouse
