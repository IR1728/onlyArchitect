#pragma once

// Geometry of UML symbols that do not fill the box they are given, shared by the canvas (Qt) and
// every exporter (SVG, PNG/Cairo, TikZ) so all of them draw the same shape.

#include <algorithm>

namespace ea::symbols {

struct Rect {
    double x{0}, y{0}, width{0}, height{0};
};

// Fork / Join: the UML synchronization bar, drawn as PlantUML does (a solid bar, a few pixels thick)
inline constexpr double SyncBarThickness = 6.0;
inline constexpr double SyncBarCornerRadius = 2.0;
inline constexpr int SyncBarDefaultLength = 120; // toolbox drop size: long side
inline constexpr int SyncBarDefaultBox = 20;     // toolbox drop size: short side (the editor's minimum)

// The bar inside a symbol's box: SyncBarThickness thick along the longer side, centred across it.
// Horizontal for a wide box (top-to-bottom flows), vertical for a tall one (left-to-right flows).
// A diagram saved with a large box (170x100) still shows a bar, not a filled block.
inline Rect sync_bar(const Rect& box) {
    if (box.width >= box.height) {
        const double t = std::min(SyncBarThickness, box.height);
        return {box.x, box.y + (box.height - t) / 2.0, box.width, t};
    }
    const double t = std::min(SyncBarThickness, box.width);
    return {box.x + (box.width - t) / 2.0, box.y, t, box.height};
}

} // namespace ea::symbols
