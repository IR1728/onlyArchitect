#pragma once

// Per-symbol colors kept in EA's t_diagramobjects.ObjectStyle ("key=value;" pairs), so a model
// colored here keeps its colors in Enterprise Architect and the other way round:
//   BCol = fill (background), LCol = line (outline), as a Windows COLORREF 0x00BBGGRR; -1 = default.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace ea::style {

using Rgb = std::uint32_t; // 0xRRGGBB

struct SymbolColors {
    std::optional<Rgb> fill; // empty: the theme's color for that kind of symbol
    std::optional<Rgb> line;
    bool operator==(const SymbolColors&) const = default;
};

SymbolColors symbol_colors(std::string_view objectStyle);

// `objectStyle` with BCol / LCol set (or removed when empty); every other key is kept as it was
std::string with_symbol_colors(std::string_view objectStyle, const SymbolColors& colors);

std::string to_hex(Rgb rgb);                   // "#rrggbb"
bool is_dark(Rgb rgb);                         // text on it should be light
inline constexpr Rgb kDarkText = 0x1f2329;     // readable on light fills
inline constexpr Rgb kLightText = 0xf5f7fa;    // readable on dark fills

} // namespace ea::style
