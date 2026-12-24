#include "SetpointCommand.h"

#include <cctype>
#include <cmath>
#include <cstdlib>

namespace polyhouse {
namespace {

const char* skip_whitespace(const char* cursor) {
  while (*cursor && std::isspace(static_cast<unsigned char>(*cursor))) {
    ++cursor;
  }
  return cursor;
}

}  // namespace

bool parse_setpoint_command(const char* line, float& temperature_c,
                            float& humidity_rh_pct) {
  if (!line) return false;

  bool have_temperature = false;
  bool have_humidity = false;
  float parsed_temperature = 0.0f;
  float parsed_humidity = 0.0f;
  const char* cursor = skip_whitespace(line);

  while (*cursor) {
    const char key = static_cast<char>(
        std::toupper(static_cast<unsigned char>(*cursor)));
    if (key != 'T' && key != 'H') return false;
    if ((key == 'T' && have_temperature) || (key == 'H' && have_humidity)) {
      return false;
    }

    cursor = skip_whitespace(cursor + 1);
    char* value_end = nullptr;
    const float value = std::strtof(cursor, &value_end);
    if (value_end == cursor || !std::isfinite(value)) return false;
    cursor = skip_whitespace(value_end);

    if (key == 'T') {
      parsed_temperature = value;
      have_temperature = true;
    } else {
      parsed_humidity = value;
      have_humidity = true;
    }
  }

  if (!have_temperature || !have_humidity) return false;
  temperature_c = parsed_temperature;
  humidity_rh_pct = parsed_humidity;
  return true;
}

}  // namespace polyhouse
