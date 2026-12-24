#include "DwinProtocol.h"

namespace polyhouse {
namespace {

constexpr std::size_t kNumericFrameLength = 8;
constexpr std::size_t kTextFrameOverhead = 8;
constexpr std::uint8_t kHeaderHigh = 0x5A;
constexpr std::uint8_t kHeaderLow = 0xA5;
constexpr std::uint8_t kWriteVpCommand = 0x82;

}  // namespace

std::size_t make_dwin_write_u16(std::uint16_t vp, std::uint16_t value,
                                std::uint8_t* frame, std::size_t capacity) {
  if (!frame || capacity < kNumericFrameLength) return 0;
  frame[0] = kHeaderHigh;
  frame[1] = kHeaderLow;
  frame[2] = 0x05;
  frame[3] = kWriteVpCommand;
  frame[4] = static_cast<std::uint8_t>(vp >> 8U);
  frame[5] = static_cast<std::uint8_t>(vp & 0xFFU);
  frame[6] = static_cast<std::uint8_t>(value >> 8U);
  frame[7] = static_cast<std::uint8_t>(value & 0xFFU);
  return kNumericFrameLength;
}

std::size_t make_dwin_write_text(std::uint16_t vp, const char* text,
                                 std::size_t text_length,
                                 std::size_t max_text_length,
                                 std::uint8_t* frame, std::size_t capacity) {
  if (!frame || !text || text_length > max_text_length ||
      text_length > 247 || capacity < kTextFrameOverhead + text_length) {
    return 0;
  }

  const std::size_t frame_length = kTextFrameOverhead + text_length;
  const std::size_t payload_length = frame_length - 3;
  for (std::size_t i = 0; i < text_length; ++i) {
    const unsigned char character = static_cast<unsigned char>(text[i]);
    if (character < 0x20 || character > 0x7E) return 0;
  }

  frame[0] = kHeaderHigh;
  frame[1] = kHeaderLow;
  frame[2] = static_cast<std::uint8_t>(payload_length);
  frame[3] = kWriteVpCommand;
  frame[4] = static_cast<std::uint8_t>(vp >> 8U);
  frame[5] = static_cast<std::uint8_t>(vp & 0xFFU);
  for (std::size_t i = 0; i < text_length; ++i) {
    frame[6 + i] = static_cast<std::uint8_t>(text[i]);
  }
  frame[6 + text_length] = 0xFF;
  frame[7 + text_length] = 0xFF;
  return frame_length;
}

}  // namespace polyhouse
