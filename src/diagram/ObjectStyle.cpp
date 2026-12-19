#include "ea/diagram/ObjectStyle.hpp"
#include <charconv>
#include <cstdio>

namespace ea::style {

namespace {

constexpr std::string_view FillKey = "BCol";
constexpr std::string_view LineKey = "LCol";

struct Pair {
    std::string_view key, value;
    bool hasEq{false};
};

// Calls `visit(pair)` for every "key=value;" item; a view into `style`, so nothing is allocated
template <class Visit>
void for_each_pair(std::string_view style, Visit&& visit) {
    while (!style.empty()) {
        const auto end = style.find(';');
        const std::string_view item = style.substr(0, end);
        style = end == std::string_view::npos ? std::string_view{} : style.substr(end + 1);
        if (item.empty()) continue;
        const auto eq = item.find('=');
        visit(eq == std::string_view::npos ? Pair{item, {}, false} : Pair{item.substr(0, eq), item.substr(eq + 1), true});
    }
}

// COLORREF 0x00BBGGRR <-> 0xRRGGBB (the swap is its own inverse)
Rgb swap_red_blue(Rgb c) { return ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF); }

std::optional<Rgb> color_of(std::string_view value) {
    long parsed = -1;
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (ec != std::errc() || parsed < 0 || parsed > 0xFFFFFF) return std::nullopt; // -1: default
    return swap_red_blue(static_cast<Rgb>(parsed));
}

} // namespace

// Called on every repaint of every symbol: one pass over the string, no allocation
SymbolColors symbol_colors(std::string_view objectStyle) {
    SymbolColors colors;
    bool fillSeen = false, lineSeen = false; // the first occurrence of a key wins
    for_each_pair(objectStyle, [&](const Pair& p) {
        if (!fillSeen && p.key == FillKey) {
            fillSeen = true;
            colors.fill = color_of(p.value);
        } else if (!lineSeen && p.key == LineKey) {
            lineSeen = true;
            colors.line = color_of(p.value);
        }
    });
    return colors;
}

std::string with_symbol_colors(std::string_view objectStyle, const SymbolColors& colors) {
    std::string out;
    out.reserve(objectStyle.size() + 32);
    for_each_pair(objectStyle, [&out](const Pair& p) {
        if (p.key == FillKey || p.key == LineKey) return;
        if (p.hasEq) out.append(p.key).append("=").append(p.value).append(";");
        else out.append(p.key).append(";");
    });
    if (colors.fill) out += std::string(FillKey) + "=" + std::to_string(swap_red_blue(*colors.fill)) + ";";
    if (colors.line) out += std::string(LineKey) + "=" + std::to_string(swap_red_blue(*colors.line)) + ";";
    return out;
}

std::string to_hex(Rgb rgb) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%06x", static_cast<unsigned>(rgb & 0xFFFFFF));
    return buf;
}

bool is_dark(Rgb rgb) {
    // Relative luminance (ITU-R BT.709 weights on 0..255), threshold at mid grey
    const double r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return 0.2126 * r + 0.7152 * g + 0.0722 * b < 140.0;
}

} // namespace ea::style
