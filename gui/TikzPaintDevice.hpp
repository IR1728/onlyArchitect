#pragma once
// A QPaintDevice that turns QPainter calls into TikZ, so LaTeX gets exactly what the canvas draws:
// the diagram is painted onto it by the same code that paints the screen, SVG, PNG and PDF.
//
// Paths, fills, strokes (width, dashes, caps, joins), linear gradients, clipping and opacity map
// to TikZ. Text becomes the outlines of the very glyphs Qt lays out (same font, shaping, kerning),
// each glyph defined once per document as a macro and placed with a transform.
// Coordinates: 1 px of the canvas = 0.75 pt (96 dpi), y pointing up as TikZ expects.

#include <QPaintDevice>
#include <QSizeF>
#include <QString>
#include <memory>
#include <QHash>
#include <unordered_map>
#include <string>

namespace ea::gui {

// Glyph macros already defined (\gdef, so they live for the whole document): share one between all
// the pictures of a document so each glyph is written once
struct TikzGlyphTable {
    // Looked up once per glyph drawn, so keyed by integers, not strings: a font id per distinct
    // (family, style, size, weight) and, per glyph, kind | font id | glyph index -> macro number
    // (-1 for a blank glyph). Numbers follow insertion order, so the output is deterministic.
    QHash<QString, quint32> fonts;
    std::unordered_map<quint64, int> glyphs;
};

class TikzPaintEngine;

class TikzPaintDevice : public QPaintDevice {
public:
    TikzPaintDevice(const QSizeF& size, TikzGlyphTable& glyphs);
    ~TikzPaintDevice() override;

    QPaintEngine* paintEngine() const override;

    // After painting: one tikzpicture with the colors it uses; standalone LaTeX needs
    // \usepackage{tikz} and nothing else
    std::string picture() const;

protected:
    int metric(PaintDeviceMetric metric) const override;

private:
    QSizeF m_size;
    std::unique_ptr<TikzPaintEngine> m_engine;
};

} // namespace ea::gui
