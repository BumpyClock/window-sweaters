#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace window_sweaters::icon_yarn {

inline constexpr std::size_t MotifHeight = 6;
using MotifRows = std::array<std::string, MotifHeight>;

MotifRows GenerateMotif(std::uint32_t seed, std::string_view glyph);
std::string_view DiamondGlyph(std::size_t side) noexcept;
void RemoveIsolatedCells(std::span<std::string> rows);

}
