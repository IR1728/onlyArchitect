#include "ea/diagram/ObjectStyle.hpp"
#include <charconv>
#include <cstdio>
#include <vector>

namespace ea::style {

namespace {

constexpr std::string_view FillKey = "BCol";
constexpr std::string_view LineKey = "LCol";

struct Pair {
    std::string_view key, value;
};

std::vector<Pair> split_pairs(std::string_view style) {
    std::vector<Pair> pairs;
    while (!style.empty()) {
        const auto end = style.find(';');
        const std::string_view item = style.substr(0, end);
        style = end == std::string_view::npos ? std::string_view{} : style.substr(end + 1);
        if (item.empty()) continue;
        const auto eq = item.find('=');
        pairs.push_back(eq == std::string_view::npos ? Pair{item, {}} : Pair{item.substr(0, eq), item.substr(eq + 1)});
    }
    return pairs;
}

// COLORREF 0x00BBGGRR <-> 0xRRGGBB (the swap is its own inverse)
Rgb swap_red_blue(Rgb c) { return ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF); }

std::optional<Rgb> color_of(const std::vector<Pair>& pairs, std::string_view key) {
    for (const auto& p : pairs) {
        if (p.key != key) continue;
        long value = -1;
        const auto [ptr, ec] = std::from_chars(p.value.data(), p.value.data() + p.value.size(), value);
        if (ec != std::errc() || value < 0 || value > 0xFFFFFF) return std::nullopt; // -1: default
        return swap_red_blue(static_cast<Rgb>(value));
    }
    return std::nullopt;
}

} // namespace

SymbolColors symbol_colors(std::string_view objectStyle) {
    const auto pairs = split_pairs(objectStyle);
    return {color_of(pairs, FillKey), color_of(pairs, LineKey)};
}

std::string with_symbol_colors(std::string_view objectStyle, const SymbolColors& colors) {
    std::string out;
    for (const auto& p : split_pairs(objectStyle)) {
        if (p.key == FillKey || p.key == LineKey) continue;
        out.append(p.key).append("=").append(p.value).append(";");
    }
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
