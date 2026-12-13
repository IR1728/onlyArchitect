#include "TikzPaintDevice.hpp"
#include <QGlyphRun>
#include <QImage>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRawFont>
#include <QTextLayout>
#include <cmath>
#include <climits>
#include <cstdio>

namespace ea::gui {

namespace {

constexpr double PtPerPx = 0.75; // 96 dpi canvas -> TeX points

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.2f", std::abs(v) < 0.005 ? 0.0 : v);
    std::string s = buf;
    while (!s.empty() && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s;
}

std::string point(const QPointF& p) { return "(" + num(p.x() * PtPerPx) + "," + num(-p.y() * PtPerPx) + ")"; }

double scaleOf(const QTransform& t) { return std::sqrt(std::abs(t.m11() * t.m22() - t.m12() * t.m21())); }

// TikZ path syntax for a path already in device pixels
std::string pathSyntax(const QPainterPath& path) {
    std::string out;
    QPointF start, last;
    int segments = 0;
    const auto closeIfBack = [&]() {
        if (segments > 0 && last == start) out += " -- cycle";
    };
    for (int i = 0; i < path.elementCount(); ++i) {
        const auto e = path.elementAt(i);
        switch (e.type) {
            case QPainterPath::MoveToElement:
                closeIfBack();
                start = last = QPointF(e.x, e.y);
                segments = 0;
                out += " " + point(start);
                break;
            case QPainterPath::LineToElement:
                last = QPointF(e.x, e.y);
                ++segments;
                out += " -- " + point(last);
                break;
            case QPainterPath::CurveToElement: {
                if (i + 2 >= path.elementCount()) break;
                const auto c2 = path.elementAt(i + 1), end = path.elementAt(i + 2);
                last = QPointF(end.x, end.y);
                ++segments;
                out += " .. controls " + point(QPointF(e.x, e.y)) + " and " + point(QPointF(c2.x, c2.y)) + " .. " + point(last);
                i += 2;
                break;
            }
            case QPainterPath::CurveToDataElement: break;
        }
    }
    closeIfBack();
    return out;
}

} // namespace

class TikzPaintEngine : public QPaintEngine {
public:
    explicit TikzPaintEngine(TikzGlyphTable& glyphs) : QPaintEngine(QPaintEngine::AllFeatures), m_glyphs(glyphs) {}

    bool begin(QPaintDevice*) override { return true; }
    bool end() override {
        closeClip();
        return true;
    }
    Type type() const override { return QPaintEngine::User; }

    void updateState(const QPaintEngineState& state) override {
        const auto flags = state.state();
        if (flags & DirtyPen) m_pen = state.pen();
        if (flags & DirtyBrush) m_brush = state.brush();
        if (flags & DirtyTransform) m_transform = state.transform();
        if (flags & DirtyOpacity) m_opacity = state.opacity();
        if (flags & (DirtyClipPath | DirtyClipRegion | DirtyClipEnabled)) m_clipDirty = true;
    }

    void drawPath(const QPainterPath& path) override { emitPath(m_transform.map(path), m_brush, m_pen, path.fillRule()); }

    void drawPolygon(const QPointF* points, int count, PolygonDrawMode mode) override {
        if (count < 2) return;
        QPainterPath path;
        path.moveTo(points[0]);
        for (int i = 1; i < count; ++i) path.lineTo(points[i]);
        if (mode == PolylineMode) {
            emitPath(m_transform.map(path), QBrush(Qt::NoBrush), m_pen, Qt::WindingFill);
            return;
        }
        path.closeSubpath();
        emitPath(m_transform.map(path), m_brush, m_pen, mode == OddEvenMode ? Qt::OddEvenFill : Qt::WindingFill);
    }

    void drawPixmap(const QRectF& r, const QPixmap& pm, const QRectF& sr) override { drawCells(r, pm.toImage(), sr); }
    void drawImage(const QRectF& r, const QImage& image, const QRectF& sr, Qt::ImageConversionFlags) override {
        drawCells(r, image, sr);
    }

    // The glyphs Qt itself lays out for this run (fallback fonts, kerning, shaping), as their outlines.
    // Upright text (the canvas never rotates labels) uses one TeX box per glyph, drawn once per
    // document and copied: a copy costs a few words of TeX memory where an inline outline costs
    // hundreds, which is what keeps a large project within pdflatex's limits.
    void drawTextItem(const QPointF& p, const QTextItem& item) override {
        const QString text = item.text();
        if (text.isEmpty() || m_pen.style() == Qt::NoPen) return;
        syncClip();
        QTextLayout layout(text, item.font(), paintDevice());
        QTextOption option;
        option.setWrapMode(QTextOption::NoWrap);
        if (item.renderFlags() & QTextItem::RightToLeft) option.setTextDirection(Qt::RightToLeft);
        layout.setTextOption(option);
        layout.beginLayout();
        QTextLine line = layout.createLine();
        if (!line.isValid()) return;
        line.setLineWidth(1e6);
        layout.endLayout();
        const qreal ascent = line.ascent();

        struct Placed {
            QRawFont font;
            quint32 index;
            QPointF origin; // baseline origin, logical coordinates
        };
        std::vector<Placed> glyphs;
        for (const QGlyphRun& run : layout.glyphRuns()) {
            const auto indexes = run.glyphIndexes();
            const auto positions = run.positions();
            for (qsizetype i = 0; i < indexes.size(); ++i) {
                glyphs.push_back({run.rawFont(), indexes[i], p + QPointF(positions[i].x(), positions[i].y() - ascent)});
            }
        }
        if (glyphs.empty()) return;

        const QColor color = penColor();
        std::string defs, uses;
        const QTransform& t = m_transform;
        const bool upright = std::abs(t.m11() - 1) < 1e-6 && std::abs(t.m22() - 1) < 1e-6 && std::abs(t.m12()) < 1e-6 &&
                             std::abs(t.m21()) < 1e-6;
        bool oneBaseline = true;
        for (const auto& g : glyphs) oneBaseline = oneBaseline && std::abs(g.origin.y() - glyphs.front().origin.y()) < 0.01;

        if (upright && oneBaseline) {
            const QPointF start = t.map(glyphs.front().origin);
            double x = start.x();
            for (const auto& g : glyphs) {
                const std::string box = glyphBox(g.font, g.index, defs);
                if (box.empty()) continue;
                const double gx = t.map(g.origin).x();
                if (std::abs(gx - x) > 1e-3) uses += "\\kern" + num((gx - x) * PtPerPx) + "pt";
                uses += "\\copy\\csname " + box + "\\endcsname";
                x = gx;
            }
            if (uses.empty()) return;
            m_body += defs + "\\begin{pgfscope}";
            if (const double a = color.alphaF() * m_opacity; a < 0.999) m_body += "\\pgfsetfillopacity{" + num(a) + "}";
            m_body += "\\pgftext[left,base,at={\\pgfqpoint{" + num(start.x() * PtPerPx) + "pt}{" + num(-start.y() * PtPerPx) +
                      "pt}}]{\\color{" + colorName(color) + "}" + uses + "}\\end{pgfscope}\n";
            return;
        }

        // Any other transform: each glyph's outline placed with its own matrix
        for (const auto& g : glyphs) {
            const std::string name = glyphPath(g.font, g.index, defs);
            if (name.empty()) continue;
            const QTransform gt = QTransform::fromTranslate(g.origin.x(), g.origin.y()) * t;
            uses += "{\\pgftransformcm{" + num4(PtPerPx * gt.m11()) + "}{" + num4(-PtPerPx * gt.m12()) + "}{" +
                    num4(PtPerPx * gt.m21()) + "}{" + num4(-PtPerPx * gt.m22()) + "}{\\pgfqpoint{" + num(PtPerPx * gt.dx()) +
                    "pt}{" + num(-PtPerPx * gt.dy()) + "pt}}\\csname " + name + "\\endcsname}";
        }
        if (uses.empty()) return;
        m_body += defs + "\\begin{pgfscope}\\pgfsetfillcolor{" + colorName(color) + "}";
        if (const double a = color.alphaF() * m_opacity; a < 0.999) m_body += "\\pgfsetfillopacity{" + num(a) + "}";
        m_body += uses + "\\pgfusepath{fill}\\end{pgfscope}\n";
    }

    std::string m_body;
    std::map<QRgb, std::string> m_colors;

    void closeClip() {
        if (!m_clipOpen) return;
        m_body += "\\end{scope}\n";
        m_clipOpen = false;
    }

private:
    static std::string num4(double v) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.5f", v);
        return buf;
    }

    std::string colorName(const QColor& c) {
        const QRgb rgb = c.rgb() & 0xFFFFFF;
        auto it = m_colors.find(rgb);
        if (it != m_colors.end()) return it->second;
        char buf[16];
        std::snprintf(buf, sizeof buf, "oa%06X", static_cast<unsigned>(rgb));
        return m_colors.emplace(rgb, buf).first->second;
    }

    QColor penColor() const {
        if (const QGradient* g = m_pen.brush().gradient(); g && !g->stops().isEmpty()) return g->stops().first().second;
        return m_pen.color();
    }

    static std::string glyphKey(const QRawFont& raw, quint32 index) {
        return (raw.familyName() + "|" + raw.styleName() + "|" + QString::number(raw.pixelSize()) + "|" +
                QString::number(raw.weight()) + "|" + QString::number(raw.style()) + "|" + QString::number(index))
            .toStdString();
    }

    // A macro number for `key`, or -1 if the glyph is blank (a space); `fresh` when just created
    int glyphId(const std::string& key, const QPainterPath& outline, bool& fresh) {
        fresh = false;
        if (auto it = m_glyphs.ids.find(key); it != m_glyphs.ids.end()) return it->second;
        const int id = outline.isEmpty() ? -1 : static_cast<int>(m_glyphs.ids.size());
        m_glyphs.ids.emplace(key, id);
        fresh = id >= 0;
        return id;
    }

    // The outline as path commands in the glyph's own pixels (\gdef: shared by the whole document)
    std::string glyphPath(const QRawFont& raw, quint32 index, std::string& defs) {
        const std::string key = "p|" + glyphKey(raw, index);
        bool fresh = false;
        const QPainterPath glyph = m_glyphs.ids.count(key) ? QPainterPath() : raw.pathForGlyph(index);
        const int id = glyphId(key, glyph, fresh);
        if (id < 0) return "";
        const std::string name = "oag" + std::to_string(id);
        if (!fresh) return name;
        std::string body;
        for (int i = 0; i < glyph.elementCount(); ++i) {
            const auto e = glyph.elementAt(i);
            if (e.type == QPainterPath::MoveToElement) {
                body += "\\oaM{" + num(e.x) + "}{" + num(e.y) + "}";
            } else if (e.type == QPainterPath::LineToElement) {
                body += "\\oaL{" + num(e.x) + "}{" + num(e.y) + "}";
            } else if (e.type == QPainterPath::CurveToElement && i + 2 < glyph.elementCount()) {
                const auto c2 = glyph.elementAt(i + 1), end = glyph.elementAt(i + 2);
                body += "\\oaC{" + num(e.x) + "}{" + num(e.y) + "}{" + num(c2.x) + "}{" + num(c2.y) + "}{" + num(end.x) + "}{" +
                        num(end.y) + "}";
                i += 2;
            }
        }
        defs += "\\expandafter\\gdef\\csname " + name + "\\endcsname{" + body + "}\n";
        return name;
    }

    // The glyph filled once into a zero-width TeX box (one PDF literal, in bp); copies reuse it
    std::string glyphBox(const QRawFont& raw, quint32 index, std::string& defs) {
        const std::string key = "b|" + glyphKey(raw, index);
        bool fresh = false;
        const QPainterPath glyph = m_glyphs.ids.count(key) ? QPainterPath() : raw.pathForGlyph(index);
        const int id = glyphId(key, glyph, fresh);
        if (id < 0) return "";
        const std::string name = "oagb" + std::to_string(id);
        if (!fresh) return name;
        constexpr double BpPerPx = 0.75 * 72.0 / 72.27; // TeX pt are used everywhere else
        const auto pt = [&](double x, double y) { return num(x * BpPerPx) + " " + num(-y * BpPerPx); };
        std::string ops;
        for (int i = 0; i < glyph.elementCount(); ++i) {
            const auto e = glyph.elementAt(i);
            if (e.type == QPainterPath::MoveToElement) {
                ops += pt(e.x, e.y) + " m ";
            } else if (e.type == QPainterPath::LineToElement) {
                ops += pt(e.x, e.y) + " l ";
            } else if (e.type == QPainterPath::CurveToElement && i + 2 < glyph.elementCount()) {
                const auto c2 = glyph.elementAt(i + 1), end = glyph.elementAt(i + 2);
                ops += pt(e.x, e.y) + " " + pt(c2.x, c2.y) + " " + pt(end.x, end.y) + " c ";
                i += 2;
            }
        }
        defs += "\\expandafter\\newsavebox\\csname " + name + "\\endcsname\\global\\setbox\\csname " + name +
                "\\endcsname=\\hbox to 0pt{\\oaG{" + ops + "f}\\hss}\n";
        return name;
    }

    void syncClip() {
        if (!m_clipDirty) return;
        m_clipDirty = false;
        const bool has = painter() && painter()->hasClipping();
        const QPainterPath clip = has ? painter()->transform().map(painter()->clipPath()) : QPainterPath();
        if (has == m_clipOpen && (!has || clip == m_clip)) return;
        closeClip();
        if (!has) return;
        m_body += "\\begin{scope}\\clip" + pathSyntax(clip) + ";\n"; // \\clip takes no options
        m_clip = clip;
        m_clipOpen = true;
    }

    void emitPath(const QPainterPath& path, const QBrush& brush, const QPen& pen, Qt::FillRule rule) {
        if (path.isEmpty()) return;
        const bool fill = brush.style() != Qt::NoBrush && (brush.gradient() || brush.color().alpha() > 0);
        const bool stroke = pen.style() != Qt::NoPen && pen.brush().style() != Qt::NoBrush;
        if (!fill && !stroke) return;
        syncClip();
        std::string opts;
        const auto add = [&opts](const std::string& o) { opts += (opts.empty() ? "" : ",") + o; };
        if (fill) {
            const QGradient* g = brush.gradient();
            if (g && g->type() == QGradient::LinearGradient && g->stops().size() >= 2) {
                const auto* lg = static_cast<const QLinearGradient*>(g);
                const QTransform t = brush.transform() * m_transform;
                const QPointF d = t.map(lg->finalStop()) - t.map(lg->start());
                const auto stops = g->stops();
                // TikZ axis shading: start color on the side the gradient starts from
                add("top color=" + colorName(stops.first().second));
                add("bottom color=" + colorName(stops.last().second));
                if (stops.size() >= 3) add("middle color=" + colorName(stops.at(stops.size() / 2).second));
                add("shading angle=" + num(std::atan2(d.x(), d.y()) * 180.0 / M_PI));
            } else {
                const QColor c = g && !g->stops().isEmpty() ? g->stops().first().second : brush.color();
                add("fill=" + colorName(c));
                if (const double a = c.alphaF() * m_opacity; a < 0.999) add("fill opacity=" + num(a));
            }
            if (rule == Qt::OddEvenFill) add("even odd rule");
        }
        if (stroke) {
            QColor c = pen.color();
            if (const QGradient* g = pen.brush().gradient(); g && !g->stops().isEmpty()) c = g->stops().first().second;
            add("draw=" + colorName(c));
            if (const double a = c.alphaF() * m_opacity; a < 0.999) add("draw opacity=" + num(a));
            const double width = pen.isCosmetic() ? std::max(1.0, pen.widthF()) : pen.widthF() * scaleOf(m_transform);
            add("line width=" + num(std::max(width, 0.01) * PtPerPx) + "pt");
            switch (pen.capStyle()) {
                case Qt::FlatCap: break; // TikZ default: butt
                case Qt::SquareCap: add("line cap=rect"); break;
                case Qt::RoundCap: add("line cap=round"); break;
                default: break;
            }
            switch (pen.joinStyle()) {
                case Qt::RoundJoin: add("line join=round"); break;
                case Qt::BevelJoin: add("line join=bevel"); break;
                default: break; // miter
            }
            if (pen.style() != Qt::SolidLine) {
                const auto pattern = pen.dashPattern(); // in pen widths
                std::string dash;
                for (qsizetype i = 0; i + 1 < pattern.size(); i += 2) {
                    dash += " on " + num(pattern[i] * width * PtPerPx) + "pt off " + num(pattern[i + 1] * width * PtPerPx) + "pt";
                }
                if (!dash.empty()) add("dash pattern=" + dash.substr(1));
                if (pen.dashOffset() != 0.0) add("dash phase=" + num(pen.dashOffset() * width * PtPerPx) + "pt");
            }
        }
        m_body += "\\path[" + opts + "]" + pathSyntax(path) + ";\n";
    }

    // Small raster images (icons) as runs of colored cells, row by row
    void drawCells(const QRectF& r, const QImage& source, const QRectF& sr) {
        QImage image = source.copy(sr.toAlignedRect()).convertToFormat(QImage::Format_ARGB32);
        if (image.isNull()) return;
        constexpr int MaxSide = 160;
        if (image.width() > MaxSide || image.height() > MaxSide) {
            image = image.scaled(MaxSide, MaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        const double cw = r.width() / image.width(), ch = r.height() / image.height();
        for (int y = 0; y < image.height(); ++y) {
            const auto* row = reinterpret_cast<const QRgb*>(image.constScanLine(y));
            for (int x = 0; x < image.width();) {
                const QRgb px = row[x];
                int run = 1;
                while (x + run < image.width() && row[x + run] == px) ++run;
                if (qAlpha(px) > 8) {
                    QPainterPath cell;
                    cell.addRect(QRectF(r.x() + x * cw, r.y() + y * ch, run * cw, ch));
                    emitPath(m_transform.map(cell), QBrush(QColor::fromRgba(px)), QPen(Qt::NoPen), Qt::WindingFill);
                }
                x += run;
            }
        }
    }

    TikzGlyphTable& m_glyphs;
    QPen m_pen;
    QBrush m_brush;
    QTransform m_transform;
    double m_opacity{1.0};
    bool m_clipDirty{true};
    bool m_clipOpen{false};
    QPainterPath m_clip;
};

TikzPaintDevice::TikzPaintDevice(const QSizeF& size, TikzGlyphTable& glyphs)
    : m_size(size), m_engine(std::make_unique<TikzPaintEngine>(glyphs)) {}

TikzPaintDevice::~TikzPaintDevice() = default;

QPaintEngine* TikzPaintDevice::paintEngine() const { return m_engine.get(); }

int TikzPaintDevice::metric(PaintDeviceMetric metric) const {
    switch (metric) {
        case PdmWidth: return static_cast<int>(std::ceil(m_size.width()));
        case PdmHeight: return static_cast<int>(std::ceil(m_size.height()));
        case PdmWidthMM: return static_cast<int>(std::ceil(m_size.width() * 25.4 / 96.0));
        case PdmHeightMM: return static_cast<int>(std::ceil(m_size.height() * 25.4 / 96.0));
        case PdmNumColors: return INT_MAX;
        case PdmDepth: return 32;
        case PdmDpiX:
        case PdmDpiY:
        case PdmPhysicalDpiX:
        case PdmPhysicalDpiY: return 96;
        case PdmDevicePixelRatio: return 1;
        case PdmDevicePixelRatioScaled: return static_cast<int>(devicePixelRatioFScale());
        default: return QPaintDevice::metric(metric);
    }
}

std::string TikzPaintDevice::picture() const {
    std::string out = "\\begin{tikzpicture}[x=1pt,y=1pt]\n"
                      // glyph outlines: points in the glyph's own pixels, placed by \\pgftransformcm
                      "\\def\\oaM#1#2{\\pgfpathmoveto{\\pgfqpoint{#1pt}{#2pt}}}"
                      "\\def\\oaL#1#2{\\pgfpathlineto{\\pgfqpoint{#1pt}{#2pt}}}"
                      "\\def\\oaC#1#2#3#4#5#6{\\pgfpathcurveto{\\pgfqpoint{#1pt}{#2pt}}{\\pgfqpoint{#3pt}{#4pt}}{\\pgfqpoint{#5pt}{#6pt}}}%\n"
                      // a PDF literal at the current point (pdfLaTeX, LuaLaTeX, XeLaTeX)
                      "\\makeatletter\\def\\oaG#1{\\pgfsys@invoke{#1}}\\makeatother%\n";
    for (const auto& [rgb, name] : m_engine->m_colors) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "%06X", static_cast<unsigned>(rgb));
        out += "\\definecolor{" + name + "}{HTML}{" + hex + "}";
    }
    out += "%\n\\useasboundingbox (0,0) rectangle (" + num(m_size.width() * PtPerPx) + "," + num(-m_size.height() * PtPerPx) +
           ");\n";
    out += m_engine->m_body; // a clip scope still open was closed when painting ended
    out += "\\end{tikzpicture}%\n";
    return out;
}

} // namespace ea::gui
