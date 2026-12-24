#pragma once

#include <cstddef>
#include <cstdint>

namespace polyhouse {

std::size_t make_dwin_write_u16(std::uint16_t vp, std::uint16_t value,
                                std::uint8_t* frame, std::size_t capacity);
std::size_t make_dwin_write_text(std::uint16_t vp, const char* text,
                                 std::size_t text_length,
                                 std::size_t max_text_length,
                                 std::uint8_t* frame, std::size_t capacity);

}  // namespace polyhouse
