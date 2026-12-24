#include "DwinDisplay.h"

#include <cmath>
#include <limits>

#include "DwinDisplayConfig.h"
#include "DwinProtocol.h"

namespace polyhouse {
namespace {

constexpr std::size_t kMaxTelemetryFrames = 40;
constexpr char kStatusOk[] = "OK";
constexpr char kStatusSensorError[] = "SENSOR ERROR";
constexpr char kStatusValueRange[] = "VALUE RANGE";

bool to_display_word(float value, std::uint16_t& word) {
  if (!std::isfinite(value) || value < 0.0f ||
      value > static_cast<float>(std::numeric_limits<std::uint16_t>::max())) {
    return false;
  }
  word = static_cast<std::uint16_t>(std::lround(value));
  return true;
}

std::size_t append_status(const char* status, std::size_t length,
                          std::uint8_t* frames, std::size_t capacity,
                          std::size_t offset) {
  const std::size_t written = make_dwin_write_text(
      kDwinDisplayMap.status_vp, status, length,
      kDwinDisplayMap.status_text_capacity, frames + offset,
      capacity - offset);
  return written == 0 ? 0 : offset + written;
}

}  // namespace

std::size_t make_dwin_telemetry(const LocalState& state, bool sensor_fresh,
                                std::uint8_t* frames,
                                std::size_t capacity) {
  if (!frames || capacity < 8) return 0;
  std::size_t offset = 0;
  if (!sensor_fresh || !state.environment_valid) {
    return append_status(kStatusSensorError, sizeof(kStatusSensorError) - 1,
                         frames, capacity, offset);
  }

  std::uint16_t humidity_word = 0;
  std::uint16_t temperature_word = 0;
  if (!to_display_word(state.humidity_rh_pct, humidity_word) ||
      !to_display_word(state.temperature_c, temperature_word)) {
    return append_status(kStatusValueRange,
                         sizeof(kStatusValueRange) - 1, frames,
                         capacity, offset);
  }

  offset += make_dwin_write_u16(kDwinDisplayMap.humidity_vp, humidity_word,
                                frames + offset, capacity - offset);
  offset += make_dwin_write_u16(kDwinDisplayMap.temperature_vp,
                                temperature_word, frames + offset,
                                capacity - offset);
  if (offset > kMaxTelemetryFrames) return 0;
  return append_status(kStatusOk, sizeof(kStatusOk) - 1, frames, capacity,
                       offset);
}

}  // namespace polyhouse
