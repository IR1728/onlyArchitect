#include "TikzPaintDevice.hpp"
#include <QGlyphRun>
#include <QImage>
#include <QPaintEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRawFont>
#include <QTextLayout>
#include <charconv>
#include <climits>
#include <cmath>
#include <map>
#include <string_view>
#include <vector>

namespace ea::gui {

// Everything is appended straight into one growing buffer: no temporary std::string per number,
// point or option (a large project writes millions of them). Numbers use std::to_chars, which is
// locale-independent, never allocates and rounds exactly like printf("%.2f").
namespace {

constexpr double PtPerPx = 0.75;                 // 96 dpi canvas -> TeX points
constexpr double BpPerPx = 0.75 * 72.0 / 72.27;  // glyph boxes are PDF literals, in big points

void put(std::string& out, double v, int decimals) {
    char buf[32];
    const auto end = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals).ptr;
    out.append(buf, end);
}

// Two decimals, trailing zeros dropped: "12.5", "3", "0" (never "-0")
void put(std::string& out, double v) {
    char buf[32];
    char* end = std::to_chars(buf, buf + sizeof buf, std::abs(v) < 0.005 ? 0.0 : v, std::chars_format::fixed, 2).ptr;
    while (end > buf && end[-1] == '0') --end;
    if (end > buf && end[-1] == '.') --end;
    out.append(buf, end);
}

void putPoint(std::string& out, const QPointF& p) {
    out += '(';
    put(out, p.x() * PtPerPx);
    out += ',';
    put(out, -p.y() * PtPerPx);
    out += ')';
}

double scaleOf(const QTransform& t) { return std::sqrt(std::abs(t.m11() * t.m22() - t.m12() * t.m21())); }

// TikZ path syntax for a path already in device pixels
void putPath(std::string& out, const QPainterPath& path) {
    QPointF start, last;
    int segments = 0;
    const auto closeIfBack = [&]() {
        if (segments > 0 && last == start) out += " -- cycle";
    };
    const int count = path.elementCount();
    for (int i = 0; i < count; ++i) {
        const auto e = path.elementAt(i);
        switch (e.type) {
            case QPainterPath::MoveToElement:
                closeIfBack();
                start = last = QPointF(e.x, e.y);
                segments = 0;
                out += ' ';
                putPoint(out, start);
                break;
            case QPainterPath::LineToElement:
                last = QPointF(e.x, e.y);
                ++segments;
                out += " -- ";
                putPoint(out, last);
                break;
            case QPainterPath::CurveToElement: {
                if (i + 2 >= count) break;
                const auto c2 = path.elementAt(i + 1), end = path.elementAt(i + 2);
                last = QPointF(end.x, end.y);
                ++segments;
                out += " .. controls ";
                putPoint(out, QPointF(e.x, e.y));
                out += " and ";
                putPoint(out, QPointF(c2.x, c2.y));
                out += " .. ";
                putPoint(out, last);
                i += 2;
                break;
            }
            case QPainterPath::CurveToDataElement: break;
        }
    }
    closeIfBack();
}

// Comma-separated TikZ options written in place: opt("fill=").name(...)
class Options {
public:
    explicit Options(std::string& out) : m_out(out) {}
    std::string& operator()(std::string_view key) {
        if (m_any) m_out += ',';
        m_any = true;
        m_out += key;
        return m_out;
    }

private:
    std::string& m_out;
    bool m_any{false};
};

enum class GlyphKind : quint64 { Path = 0, Box = 1ull << 63 };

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

        m_runs = layout.glyphRuns();
        m_placed.clear(); // reused: no allocation once it has grown to the longest label
        for (qsizetype r = 0; r < m_runs.size(); ++r) {
            const quint32 font = fontId(m_runs[r].rawFont()); // once per run, not per glyph
            const auto indexes = m_runs[r].glyphIndexes();
            const auto positions = m_runs[r].positions();
            for (qsizetype i = 0; i < indexes.size(); ++i) {
                m_placed.push_back({static_cast<int>(r), font, indexes[i],
                                    p + QPointF(positions[i].x(), positions[i].y() - ascent)});
            }
        }
        if (m_placed.empty()) return;

        const QColor color = penColor();
        const QTransform& t = m_transform;
        const bool upright = std::abs(t.m11() - 1) < 1e-6 && std::abs(t.m22() - 1) < 1e-6 && std::abs(t.m12()) < 1e-6 &&
                             std::abs(t.m21()) < 1e-6;
        bool oneBaseline = true;
        for (const auto& g : m_placed) oneBaseline = oneBaseline && std::abs(g.origin.y() - m_placed.front().origin.y()) < 0.01;
        m_uses.clear();
        if (upright && oneBaseline) {
            const QPointF start = t.map(m_placed.front().origin);
            double x = start.x();
            for (const auto& g : m_placed) {
                const int box = glyphBox(g);
                if (box < 0) continue;
                const double gx = t.map(g.origin).x();
                if (std::abs(gx - x) > 1e-3) {
                    m_uses += "\\kern";
                    put(m_uses, (gx - x) * PtPerPx);
                    m_uses += "pt";
                }
                m_uses += "\\copy\\csname oagb";
                m_uses += std::to_string(box);
                m_uses += "\\endcsname";
                x = gx;
            }
            if (m_uses.empty()) return;
            m_body += "\\begin{pgfscope}";
            putOpacity("\\pgfsetfillopacity{", color.alphaF());
            m_body += "\\pgftext[left,base,at={\\pgfqpoint{";
            put(m_body, start.x() * PtPerPx);
            m_body += "pt}{";
            put(m_body, -start.y() * PtPerPx);
            m_body += "pt}}]{\\color{";
            m_body += colorName(color);
            m_body += '}';
            m_body += m_uses;
            m_body += "}\\end{pgfscope}\n";
            return;
        }

        // Any other transform: each glyph's outline placed with its own matrix
        for (const auto& g : m_placed) {
            const int path = glyphPath(g);
            if (path < 0) continue;
            const QTransform gt = QTransform::fromTranslate(g.origin.x(), g.origin.y()) * t;
            m_uses += "{\\pgftransformcm{";
            put(m_uses, PtPerPx * gt.m11(), 5);
            m_uses += "}{";
            put(m_uses, -PtPerPx * gt.m12(), 5);
            m_uses += "}{";
            put(m_uses, PtPerPx * gt.m21(), 5);
            m_uses += "}{";
            put(m_uses, -PtPerPx * gt.m22(), 5);
            m_uses += "}{\\pgfqpoint{";
            put(m_uses, PtPerPx * gt.dx());
            m_uses += "pt}{";
            put(m_uses, -PtPerPx * gt.dy());
            m_uses += "pt}}\\csname oag";
            m_uses += std::to_string(path);
            m_uses += "\\endcsname}";
        }
        if (m_uses.empty()) return;
        m_body += "\\begin{pgfscope}\\pgfsetfillcolor{";
        m_body += colorName(color);
        m_body += '}';
        putOpacity("\\pgfsetfillopacity{", color.alphaF());
        m_body += m_uses;
        m_body += "\\pgfusepath{fill}\\end{pgfscope}\n";
    }

    void closeClip() {
        if (!m_clipOpen) return;
        m_body += "\\end{scope}\n";
        m_clipOpen = false;
    }

    std::string m_body;
    std::map<QRgb, std::string> m_colors; // ordered: the \definecolor lines come out deterministic

private:
    struct Placed {
        int run; // in m_runs: its font is only needed to draw a glyph the first time
        quint32 fontId;
        quint32 index;
        QPointF origin; // baseline origin, logical coordinates
    };

    const std::string& colorName(const QColor& c) {
        const QRgb rgb = c.rgb() & 0xFFFFFF;
        auto [it, fresh] = m_colors.try_emplace(rgb);
        if (fresh) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "oa%06X", static_cast<unsigned>(rgb));
            it->second = buf;
        }
        return it->second;
    }

    // `prefix` + alpha × painter opacity + "}", only when not opaque
    void putOpacity(std::string_view prefix, double alpha) {
        const double a = alpha * m_opacity;
        if (a >= 0.999) return;
        m_body += prefix;
        put(m_body, a);
        m_body += '}';
    }

    QColor penColor() const {
        if (const QGradient* g = m_pen.brush().gradient(); g && !g->stops().isEmpty()) return g->stops().first().second;
        return m_pen.color();
    }

    quint32 fontId(const QRawFont& raw) {
        const QString key = raw.familyName() + QLatin1Char('|') + raw.styleName() + QLatin1Char('|') +
                            QString::number(raw.pixelSize()) + QLatin1Char('|') + QString::number(raw.weight()) +
                            QLatin1Char('|') + QString::number(raw.style());
        const auto it = m_glyphs.fonts.constFind(key);
        if (it != m_glyphs.fonts.constEnd()) return it.value();
        const auto id = static_cast<quint32>(m_glyphs.fonts.size());
        m_glyphs.fonts.insert(key, id);
        return id;
    }

    // The macro number of a glyph (-1: blank, like a space); a new one is written to the body first,
    // \gdef'd / allocated globally so it outlives this picture and serves the whole document
    template <class Write>
    int glyphId(GlyphKind kind, const Placed& g, Write&& write) {
        const quint64 key = static_cast<quint64>(kind) | (static_cast<quint64>(g.fontId) << 32) | g.index;
        auto [it, fresh] = m_glyphs.glyphs.try_emplace(key, -1);
        if (!fresh) return it->second;
        const QPainterPath outline = m_runs[g.run].rawFont().pathForGlyph(g.index);
        if (outline.isEmpty()) return -1;
        it->second = static_cast<int>(m_glyphs.glyphs.size()) - 1; // numbered in insertion order
        write(it->second, outline);
        return it->second;
    }

    // The outline as path commands in the glyph's own pixels
    int glyphPath(const Placed& g) {
        return glyphId(GlyphKind::Path, g, [this](int id, const QPainterPath& glyph) {
            m_body += "\\expandafter\\gdef\\csname oag";
            m_body += std::to_string(id);
            m_body += "\\endcsname{";
            const int count = glyph.elementCount();
            for (int i = 0; i < count; ++i) {
                const auto e = glyph.elementAt(i);
                if (e.type == QPainterPath::MoveToElement || e.type == QPainterPath::LineToElement) {
                    m_body += e.type == QPainterPath::MoveToElement ? "\\oaM{" : "\\oaL{";
                    put(m_body, e.x);
                    m_body += "}{";
                    put(m_body, e.y);
                    m_body += '}';
                } else if (e.type == QPainterPath::CurveToElement && i + 2 < count) {
                    m_body += "\\oaC";
                    for (int k = 0; k < 3; ++k) {
                        const auto c = glyph.elementAt(i + k);
                        m_body += '{';
                        put(m_body, c.x);
                        m_body += "}{";
                        put(m_body, c.y);
                        m_body += '}';
                    }
                    i += 2;
                }
            }
            m_body += "}\n";
        });
    }

    // The glyph filled once into a zero-width TeX box (one PDF literal, in bp); copies reuse it
    int glyphBox(const Placed& g) {
        return glyphId(GlyphKind::Box, g, [this](int id, const QPainterPath& glyph) {
            const std::string name = "oagb" + std::to_string(id);
            m_body += "\\expandafter\\newsavebox\\csname ";
            m_body += name;
            m_body += "\\endcsname\\global\\setbox\\csname ";
            m_body += name;
            m_body += "\\endcsname=\\hbox to 0pt{\\oaG{";
            const auto bp = [this](double x, double y) {
                put(m_body, x * BpPerPx);
                m_body += ' ';
                put(m_body, -y * BpPerPx);
                m_body += ' ';
            };
            const int count = glyph.elementCount();
            for (int i = 0; i < count; ++i) {
                const auto e = glyph.elementAt(i);
                if (e.type == QPainterPath::MoveToElement || e.type == QPainterPath::LineToElement) {
                    bp(e.x, e.y);
                    m_body += e.type == QPainterPath::MoveToElement ? "m " : "l ";
                } else if (e.type == QPainterPath::CurveToElement && i + 2 < count) {
                    for (int k = 0; k < 3; ++k) bp(glyph.elementAt(i + k).x, glyph.elementAt(i + k).y);
                    m_body += "c ";
                    i += 2;
                }
            }
            m_body += "f}\\hss}\n";
        });
    }

    void syncClip() {
        if (!m_clipDirty) return;
        m_clipDirty = false;
        const bool has = painter() && painter()->hasClipping();
        const QPainterPath clip = has ? painter()->transform().map(painter()->clipPath()) : QPainterPath();
        if (has == m_clipOpen && (!has || clip == m_clip)) return;
        closeClip();
        if (!has) return;
        m_body += "\\begin{scope}\\clip"; // \clip takes no options
        putPath(m_body, clip);
        m_body += ";\n";
        m_clip = clip;
        m_clipOpen = true;
    }

    void emitPath(const QPainterPath& path, const QBrush& brush, const QPen& pen, Qt::FillRule rule) {
        if (path.isEmpty()) return;
        const bool fill = brush.style() != Qt::NoBrush && (brush.gradient() || brush.color().alpha() > 0);
        const bool stroke = pen.style() != Qt::NoPen && pen.brush().style() != Qt::NoBrush;
        if (!fill && !stroke) return;
        syncClip();
        m_body += "\\path[";
        Options opt(m_body);
        if (fill) {
            const QGradient* g = brush.gradient();
            if (g && g->type() == QGradient::LinearGradient && g->stops().size() >= 2) {
                const auto* lg = static_cast<const QLinearGradient*>(g);
                const QTransform t = brush.transform() * m_transform;
                const QPointF d = t.map(lg->finalStop()) - t.map(lg->start());
                const auto& stops = g->stops();
                // TikZ axis shading: start color on the side the gradient starts from
                opt("top color=") += colorName(stops.first().second);
                opt("bottom color=") += colorName(stops.last().second);
                if (stops.size() >= 3) opt("middle color=") += colorName(stops.at(stops.size() / 2).second);
                put(opt("shading angle="), std::atan2(d.x(), d.y()) * 180.0 / M_PI);
            } else {
                const QColor c = g && !g->stops().isEmpty() ? g->stops().first().second : brush.color();
                opt("fill=") += colorName(c);
                if (const double a = c.alphaF() * m_opacity; a < 0.999) put(opt("fill opacity="), a);
            }
            if (rule == Qt::OddEvenFill) opt("even odd rule");
        }
        if (stroke) {
            QColor c = pen.color();
            if (const QGradient* g = pen.brush().gradient(); g && !g->stops().isEmpty()) c = g->stops().first().second;
            opt("draw=") += colorName(c);
            if (const double a = c.alphaF() * m_opacity; a < 0.999) put(opt("draw opacity="), a);
            const double width = pen.isCosmetic() ? std::max(1.0, pen.widthF()) : pen.widthF() * scaleOf(m_transform);
            put(opt("line width="), std::max(width, 0.01) * PtPerPx);
            m_body += "pt";
            if (pen.capStyle() == Qt::SquareCap) opt("line cap=rect");
            else if (pen.capStyle() == Qt::RoundCap) opt("line cap=round"); // FlatCap: TikZ's default (butt)
            if (pen.joinStyle() == Qt::RoundJoin) opt("line join=round");
            else if (pen.joinStyle() == Qt::BevelJoin) opt("line join=bevel"); // miter: default
            if (pen.style() != Qt::SolidLine) {
                const auto pattern = pen.dashPattern(); // in pen widths
                if (pattern.size() >= 2) {
                    std::string& out = opt("dash pattern=");
                    for (qsizetype i = 0; i + 1 < pattern.size(); i += 2) {
                        out += i == 0 ? "on " : " on ";
                        put(out, pattern[i] * width * PtPerPx);
                        out += "pt off ";
                        put(out, pattern[i + 1] * width * PtPerPx);
                        out += "pt";
                    }
                }
                if (pen.dashOffset() != 0.0) {
                    put(opt("dash phase="), pen.dashOffset() * width * PtPerPx);
                    m_body += "pt";
                }
            }
        }
        m_body += ']';
        putPath(m_body, path);
        m_body += ";\n";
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
    QList<QGlyphRun> m_runs;      // scratch buffers of drawTextItem, kept to reuse their capacity
    std::vector<Placed> m_placed;
    std::string m_uses;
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
    std::string out;
    out.reserve(m_engine->m_body.size() + 1024);
    out += "\\begin{tikzpicture}[x=1pt,y=1pt]\n"
           // glyph outlines: points in the glyph's own pixels, placed by \pgftransformcm
           "\\def\\oaM#1#2{\\pgfpathmoveto{\\pgfqpoint{#1pt}{#2pt}}}"
           "\\def\\oaL#1#2{\\pgfpathlineto{\\pgfqpoint{#1pt}{#2pt}}}"
           "\\def\\oaC#1#2#3#4#5#6{\\pgfpathcurveto{\\pgfqpoint{#1pt}{#2pt}}{\\pgfqpoint{#3pt}{#4pt}}{\\pgfqpoint{#5pt}{#6pt}}}%\n"
           // a PDF literal at the current point (pdfLaTeX, LuaLaTeX, XeLaTeX)
           "\\makeatletter\\def\\oaG#1{\\pgfsys@invoke{#1}}\\makeatother%\n";
    for (const auto& [rgb, name] : m_engine->m_colors) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "%06X", static_cast<unsigned>(rgb));
        out += "\\definecolor{";
        out += name;
        out += "}{HTML}{";
        out += hex;
        out += '}';
    }
    out += "%\n\\useasboundingbox (0,0) rectangle (";
    put(out, m_size.width() * PtPerPx);
    out += ',';
    put(out, -m_size.height() * PtPerPx);
    out += ");\n";
    out += m_engine->m_body; // a clip scope still open was closed when painting ended
    out += "\\end{tikzpicture}%\n";
    return out;
}

} // namespace ea::gui
