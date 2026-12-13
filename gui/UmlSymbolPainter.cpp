#include "UmlSymbolPainter.hpp"
#include "ea/diagram/SymbolGeometry.hpp"
#include "ea/diagram/ObjectStyle.hpp"
#include "DarkTheme.hpp"
#include "ea/editor/FeatureText.hpp"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainterPath>
#include <QRegularExpression>
#include <cmath>

namespace uml_symbols {

namespace {

using ea::ObjectType;
using ea::gui::M3Spacing;
using ea::gui::M3Typography;
using ea::gui::m3;
using ea::gui::withAlpha;

constexpr qreal CornerRadius = M3Spacing::ShapeMedium;
constexpr qreal PadX = M3Spacing::UmlCompartmentPadX;
constexpr qreal PadY = M3Spacing::UmlCompartmentPadY;
constexpr qreal Gutter = M3Spacing::UmlVisibilityGutter;
constexpr qreal LineH = M3Spacing::UmlFeatureLineH;
constexpr qreal BorderWidth = 1.0;
constexpr qreal StereotypeLineH = 14.0;
constexpr qreal NameLineH = 20.0;
constexpr qreal ShadowOffsetY = 3.0;
constexpr qreal NoteFold = 12.0;

QColor mix(const QColor& a, const QColor& b, qreal t) {
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t,
                            a.blueF() * (1 - t) + b.blueF() * t);
}

// Tonal identity of each symbol kind: body fill and accent (border / glyphs)
struct Tones {
    QColor body;
    QColor header;
    QColor accent;
};

// Light (plan §3): pastel fills with a clean border per family, legible zoomed out and in print
Tones lightTonesFor(ObjectType type) {
    switch (type) {
        case ObjectType::Interface:
        case ObjectType::Enumeration: return {QColor("#F4FAF6"), QColor("#DCF2E4"), QColor("#188038")};
        case ObjectType::UseCase:
        case ObjectType::Actor: return {QColor("#F0F6FF"), QColor("#D3E3FD"), QColor("#0B57D0")};
        case ObjectType::Component:
        case ObjectType::Artifact:
        case ObjectType::Node:
        case ObjectType::Device:
        case ObjectType::ExecutionEnvironment: return {QColor("#F6F2FD"), QColor("#E8DEF8"), QColor("#6750A4")};
        case ObjectType::Activity:
        case ObjectType::Action:
        case ObjectType::State:
        case ObjectType::StateMachine: return {QColor("#FFF8F0"), QColor("#FEEAD1"), QColor("#B55908")};
        case ObjectType::Package:
        case ObjectType::Boundary: return {QColor("#F8FAFD"), QColor("#E9EEF6"), QColor("#747775")};
        case ObjectType::Note: return {QColor("#FEF9E7"), QColor("#FCEFC7"), QColor("#B06000")};
        case ObjectType::Lifeline: return {QColor("#F0F4F9"), QColor("#D3E3FD"), QColor("#0B57D0")};
        case ObjectType::Port: return {QColor("#E9EEF6"), QColor("#E9EEF6"), QColor("#00639B")};
        default: return {QColor("#FFFFFF"), QColor("#E9EEF6"), QColor("#5F6368")}; // Class, Object, DataType...
    }
}

Tones themeTonesFor(ObjectType type) {
    const auto& c = ea::gui::m3();
    if (c.isLight) return lightTonesFor(type);
    switch (type) {
        case ObjectType::Interface: return {c.surfaceContainer, c.surfaceHigh, c.tertiary};
        case ObjectType::Enumeration: return {c.surfaceContainer, c.surfaceHigh, c.secondary};
        case ObjectType::Package: return {c.surface, c.surfaceContainer, c.secondary};
        case ObjectType::Note: return {mix(c.surfaceContainer, c.warning, 0.06), c.surfaceHigh, c.warning};
        case ObjectType::UseCase: return {c.surfaceContainer, c.surfaceHigh, c.primary};
        case ObjectType::Actor: return {c.surfaceContainer, c.surfaceHigh, c.success};
        case ObjectType::Component: return {c.primaryContainer, c.surfaceHigh, c.primary};
        case ObjectType::Artifact: return {mix(c.surfaceContainer, c.tertiary, 0.10), mix(c.surfaceHigh, c.tertiary, 0.14), c.tertiary};
        case ObjectType::Node: return {mix(c.surfaceContainer, c.secondary, 0.08), c.surfaceHigh, c.secondary};
        case ObjectType::Device: return {mix(c.surfaceContainer, c.primary, 0.10), c.surfaceHigh, c.primary};
        case ObjectType::ExecutionEnvironment: return {mix(c.surfaceContainer, c.tertiary, 0.08), c.surfaceHigh, c.tertiary};
        case ObjectType::State:
        case ObjectType::StateMachine: return {c.surfaceContainer, c.surfaceHigh, c.secondary};
        case ObjectType::Requirement: return {mix(c.surfaceContainer, c.tertiary, 0.06), c.surfaceHigh, c.tertiary};
        case ObjectType::Port: return {c.surfaceHigh, c.surfaceHigh, c.secondary};
        default: return {c.surfaceContainer, c.surfaceHigh, c.outline};
    }
}

// The user's per-symbol colors (ObjectStyle BCol / LCol), or the theme's
QColor fillOr(const SymbolContent& c, const QColor& theme) { return c.fill ? *c.fill : theme; }
QColor lineOr(const SymbolContent& c, const QColor& theme) { return c.line ? *c.line : theme; }

// Text drawn on the symbol's body: on a custom fill, dark or light so it stays readable
QColor inkOn(const SymbolContent& c, const QColor& theme) {
    if (!c.fill) return theme;
    const auto rgb = static_cast<ea::style::Rgb>(c.fill->rgb() & 0xFFFFFF);
    return QColor::fromRgb(ea::style::is_dark(rgb) ? ea::style::kLightText : ea::style::kDarkText);
}
std::optional<QColor> uniformInk(const SymbolContent& c) {
    return c.fill ? std::optional<QColor>(inkOn(c, QColor())) : std::nullopt;
}

Tones tonesFor(const SymbolContent& c) {
    Tones t = themeTonesFor(c.type);
    if (c.fill) {
        const bool dark = ea::style::is_dark(static_cast<ea::style::Rgb>(c.fill->rgb() & 0xFFFFFF));
        t.body = *c.fill;
        t.header = dark ? c.fill->lighter(125) : c.fill->darker(110);
    }
    if (c.line) t.accent = *c.line;
    return t;
}

QColor visibilityColor(ea::Scope scope) {
    const auto& c = ea::gui::m3();
    switch (scope) {
        case ea::Scope::Private: return c.error;
        case ea::Scope::Protected: return c.warning;
        case ea::Scope::Package: return c.secondary;
        case ea::Scope::Public: break;
    }
    return c.success;
}

QPainterPath outlinePath(const QRectF& rect, ObjectType type) {
    QPainterPath path;
    if (type == ObjectType::UseCase) {
        path.addEllipse(rect);
    } else if (type == ObjectType::Port) {
        path.addRoundedRect(rect, M3Spacing::ShapeExtraSmall, M3Spacing::ShapeExtraSmall);
    } else {
        path.addRoundedRect(rect, CornerRadius, CornerRadius);
    }
    return path;
}

// M3 elevation 1: soft ambient shadow instead of a hard drop shadow
void paintShadow(QPainter* p, const QPainterPath& path) {
    p->fillPath(path.translated(0, ShadowOffsetY), ea::gui::m3().shadow);
}

void paintCard(QPainter* p, const QPainterPath& path, const QColor& body, const QColor& border) {
    paintShadow(p, path);
    p->fillPath(path, body);
    p->setPen(QPen(border, BorderWidth));
    p->setBrush(Qt::NoBrush);
    p->drawPath(path);
}

void drawCentered(QPainter* p, const QRectF& r, const QString& text, const QFont& font, const QColor& color,
                  int flags = Qt::AlignCenter) {
    p->setFont(font);
    p->setPen(color);
    p->drawText(r, flags, QFontMetricsF(font).elidedText(text, Qt::ElideRight, r.width()));
}

QString guillemets(const QString& stereotype) { return QStringLiteral("«%1»").arg(stereotype); }
QString decodeEaEntities(QString text);
QString formatEaHtml(QString text);
QString insertCamelBreakOpportunities(const QString& text);

// Draws wrapped text inside `rect`, smoothly shrinking pixelSize from `font`'s size down to
// `minPx` so multi-line UML names fit without vertical clipping or ugly ellipsis truncation.
void drawAutoFitText(QPainter* p, const QRectF& rect, const QString& rawText, QFont font,
                     const QColor& color, int flags, int minPx = 7) {
    const QString text = rawText.trimmed();
    if (text.isEmpty() || rect.width() <= 2.0 || rect.height() <= 2.0) return;

    int px = font.pixelSize();
    if (px <= 0) {
        px = font.pointSizeF() > 0 ? static_cast<int>(std::lround(font.pointSizeF() * 1.33)) : 11;
    }
    px = std::max(px, minPx);

    const QStringList words = text.split(QRegularExpression(QStringLiteral("[\\s\\x{200B}]+")), Qt::SkipEmptyParts);
    const QRectF measureBox(0.0, 0.0, rect.width(), 100000.0);

    auto fitsAt = [&](const QFont& f, bool checkWords) {
        const QFontMetricsF fm(f);
        if (checkWords && !(flags & Qt::TextWrapAnywhere)) {
            for (const QString& w : words) {
                if (fm.horizontalAdvance(w) > rect.width() + 1.0) return false;
            }
        }
        const QRectF br = fm.boundingRect(measureBox, flags, text);
        return br.width() <= rect.width() + 1.0 && br.height() <= rect.height() + 1.0;
    };

    font.setPixelSize(px);
    while (px > minPx && !fitsAt(font, true)) {
        --px;
        font.setPixelSize(px);
    }

    int drawFlags = flags;
    if (!fitsAt(font, true)) {
        // Still a single ultra-long unbroken token (e.g. GUIConsultarEspaciosDisponibles) wider than box:
        // allow breaking inside the long word rather than clipping it off-screen.
        drawFlags |= Qt::TextWrapAnywhere;
    }

    p->setFont(font);
    p->setPen(color);
    p->drawText(rect, drawFlags, text);
}

// ---------------------------------------------------------------------------
// Classifiers (class, interface, enumeration, package, ...)
// ---------------------------------------------------------------------------
qreal headerHeight(const SymbolContent& c, const QRectF& rect) {
    const bool hasFeatures = !c.attributes.empty() || !c.operations.empty();
    if (hasFeatures && rect.height() <= 92.0) {
        return c.stereotype.isEmpty() ? 22.0 : 32.0;
    }
    return c.stereotype.isEmpty() ? M3Spacing::UmlHeaderHeight : M3Spacing::UmlHeaderHeightStereotyped;
}

void paintHeader(QPainter* p, const QRectF& rect, const QPainterPath& card, const SymbolContent& c, const Tones& t) {
    const bool hasBody = !c.attributes.empty() || !c.operations.empty();
    const qreal hh = headerHeight(c, rect);
    const QRectF header(rect.left(), rect.top(), rect.width(), (!hasBody && rect.height() <= 85.0) ? rect.height() : hh);
    p->save();
    p->setClipPath(card); // the gradient follows the 12 px corners exactly
    QLinearGradient gradient(header.topLeft(), header.bottomRight());
    gradient.setColorAt(0.0, t.header);
    gradient.setColorAt(1.0, mix(t.header, t.body, 0.5));
    p->fillRect(header, gradient);
    p->restore();

    if (hasBody || rect.height() > 85.0) {
        p->setPen(QPen(ea::gui::m3().outlineVariant, BorderWidth));
        p->drawLine(QPointF(rect.left(), rect.top() + hh), QPointF(rect.right(), rect.top() + hh));
    }

    const qreal availW = std::max(24.0, rect.width() - 8.0);
    qreal y = rect.top() + (c.stereotype.isEmpty() ? 2.0 : 3.0);
    if (!c.stereotype.isEmpty()) {
        drawCentered(p, QRectF(rect.left() + 4.0, y, availW, StereotypeLineH), guillemets(c.stereotype),
                     M3Typography::labelMedium(),
                     c.fill ? inkOn(c, QColor())
                            : ((t.accent == ea::gui::m3().outline || t.accent == QColor("#5F6368")) ? ea::gui::m3().primary : t.accent));
        y += StereotypeLineH;
    }

    const QString cleanName = decodeEaEntities(c.name);
    QFont nameFont = (rect.width() < 120.0 || rect.height() <= 85.0) ? M3Typography::labelMedium() : M3Typography::titleMedium();
    nameFont.setBold(true);
    // Shrink smoothly in pixels (M3Typography uses pixelSize) so long CamelCase names fit without clipping
    int px = nameFont.pixelSize() > 0 ? nameFont.pixelSize() : 11;
    const QStringList words = cleanName.split(' ', Qt::SkipEmptyParts);
    auto longestWordWidth = [&]() {
        const QFontMetricsF fm(nameFont);
        qreal maxW = 0.0;
        for (const QString& w : words) maxW = std::max(maxW, fm.horizontalAdvance(w));
        return maxW;
    };
    while (px > 7 && longestWordWidth() > availW) {
        --px;
        nameFont.setPixelSize(px);
    }

    p->setFont(nameFont);
    p->setPen(inkOn(c, ea::gui::m3().onSurface));
    const qreal nameBottom = (!hasBody && rect.height() <= 85.0) ? (rect.bottom() - 3.0) : (rect.top() + hh - 2.0);
    const QRectF nameRect(rect.left() + 4.0, y, availW, std::max(14.0, nameBottom - y));
    p->drawText(nameRect, Qt::AlignCenter | Qt::TextWordWrap, cleanName);
}

// One compartment; adapts row height and font size smoothly so compact EA boxes (~70 px) show all attributes
qreal paintFeatures(QPainter* p, const QRectF& rect, qreal y, const std::vector<FeatureLine>& features,
                    const QColor& signatureColor, bool compact, std::optional<QColor> ink = std::nullopt) {
    QFont font = M3Typography::bodySmallMono();
    qreal lineH = LineH;
    qreal padY = PadY;
    qreal padX = PadX;
    qreal gutter = Gutter;
    if (compact) {
        font.setPixelSize(10);
        lineH = 14.0;
        padY = 3.0;
        padX = 6.0;
        gutter = 10.0;
    }

    const qreal availH = std::max(12.0, rect.bottom() - BorderWidth - y - 2.0 * padY);
    if (compact && !features.empty()) {
        const qreal neededH = static_cast<qreal>(features.size()) * lineH;
        if (neededH > availH) {
            lineH = std::max(11.0, availH / static_cast<qreal>(features.size()));
            if (lineH < 13.0) font.setPixelSize(9);
        }
    }

    const qreal textLeft = rect.left() + padX + gutter;
    const qreal textWidth = std::max(16.0, rect.width() - 2 * padX - gutter);

    // Shrink pixel size smoothly down to 8 px if attribute signatures/types would otherwise be elided
    int px = font.pixelSize() > 0 ? font.pixelSize() : 11;
    auto widestFeature = [&](const QFont& f) {
        const QFontMetricsF fm(f);
        qreal maxW = 0.0;
        for (const auto& feat : features) {
            const QString full = feat.type.isEmpty() ? feat.signature : (feat.signature + QStringLiteral(" : ") + feat.type);
            maxW = std::max(maxW, fm.horizontalAdvance(full));
        }
        return maxW;
    };
    while (px > 8 && widestFeature(font) > textWidth) {
        --px;
        font.setPixelSize(px);
    }

    const QFontMetricsF fm(font);
    p->setFont(font);

    y += padY;
    for (const auto& f : features) {
        if (y + lineH > rect.bottom() - BorderWidth + 1.5) return rect.bottom();
        p->setPen(ink ? *ink : visibilityColor(f.visibility));
        p->drawText(QRectF(rect.left() + padX, y, gutter, lineH), Qt::AlignLeft | Qt::AlignVCenter,
                    QString::fromStdString(ea::editor::visibility_symbol(f.visibility)));

        const QString sig = fm.elidedText(f.signature, Qt::ElideRight, textWidth);
        p->setPen(ink ? *ink : signatureColor);
        p->drawText(QRectF(textLeft, y, textWidth, lineH), Qt::AlignLeft | Qt::AlignVCenter, sig);
        const qreal typeLeft = textLeft + fm.horizontalAdvance(sig);
        if (!f.type.isEmpty() && typeLeft < textLeft + textWidth) {
            const qreal room = textLeft + textWidth - typeLeft;
            p->setPen(ink ? *ink : ea::gui::m3().secondary);
            p->drawText(QRectF(typeLeft, y, room, lineH), Qt::AlignLeft | Qt::AlignVCenter,
                        fm.elidedText(QStringLiteral(" : ") + f.type, Qt::ElideRight, room));
        }
        y += lineH;
    }
    return y + padY;
}

void paintCompartmentLine(QPainter* p, const QRectF& rect, qreal y) {
    p->setPen(QPen(ea::gui::m3().outlineVariant, BorderWidth));
    p->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
}

void paintClassifier(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const Tones t = tonesFor(c);
    const QPainterPath card = outlinePath(rect, c.type);
    paintShadow(p, card);
    p->fillPath(card, t.body);
    paintHeader(p, rect, card, c, t);

    const qreal hh = headerHeight(c, rect);
    const size_t totalRows = c.attributes.size() + c.operations.size();
    const bool compact = (rect.height() <= 96.0) ||
                         (totalRows > 0 && hh + 2 * PadY + static_cast<qreal>(totalRows) * LineH > rect.height());

    qreal y = rect.top() + hh;
    if (!c.attributes.empty()) y = paintFeatures(p, rect, y, c.attributes, ea::gui::m3().onSurfaceVariant, compact, uniformInk(c));
    const qreal minOpSpace = compact ? 16.0 : (PadY + LineH);
    if (!c.operations.empty() && y + minOpSpace <= rect.bottom()) {
        paintCompartmentLine(p, rect, y);
        paintFeatures(p, rect, y, c.operations, ea::gui::m3().onSurface, compact, uniformInk(c));
    }

    p->setPen(QPen(t.accent, BorderWidth));
    p->setBrush(Qt::NoBrush);
    p->drawPath(card);

    // Subtle visual badges so Interface / Requirement / Screen stand apart from plain Class
    if (c.type == ObjectType::Interface && rect.width() >= 70.0) {
        const qreal cx = rect.right() - 12.0;
        const qreal cy = rect.top() + 13.0;
        p->setPen(QPen(t.accent, 1.4));
        p->setBrush(t.body);
        p->drawEllipse(QPointF(cx, cy), 4.5, 4.5);
        p->drawLine(QPointF(cx - 4.5, cy), QPointF(cx - 10.0, cy));
    } else if (c.type == ObjectType::Requirement) {
        p->save();
        p->setClipPath(card);
        p->fillRect(QRectF(rect.left(), rect.top(), 4.0, rect.height()), t.accent);
        p->restore();
    } else if (c.type == ObjectType::Screen || c.type == ObjectType::GUIElement) {
        const auto& s = ea::gui::m3();
        const QColor dots[3] = {s.error, s.warning, s.success};
        p->setPen(Qt::NoPen);
        for (int i = 0; i < 3; ++i) {
            p->setBrush(dots[i]);
            p->drawEllipse(QPointF(rect.left() + 10.0 + i * 8.0, rect.top() + 9.0), 2.3, 2.3);
        }
    }
}

// ---------------------------------------------------------------------------
// Other notations
// ---------------------------------------------------------------------------
QString decodeEaEntities(QString text) {
    if (!text.contains('&')) return text;
    text.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
    text.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
    text.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
    text.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
    text.replace(QStringLiteral("&apos;"), QStringLiteral("'"));
    text.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
    static const QRegularExpression numericEntity(QStringLiteral("&#(x?[0-9A-Fa-f]+);"));
    auto it = numericEntity.globalMatch(text);
    QString out;
    int lastPos = 0;
    while (it.hasNext()) {
        const auto m = it.next();
        out += text.mid(lastPos, m.capturedStart() - lastPos);
        const QString num = m.captured(1);
        bool ok = false;
        const char32_t cp = static_cast<char32_t>(num.startsWith('x', Qt::CaseInsensitive) ? num.mid(1).toUInt(&ok, 16) : num.toUInt(&ok, 10));
        if (ok && cp > 0) {
            out += QString::fromUcs4(&cp, 1);
        } else {
            out += m.captured(0);
        }
        lastPos = m.capturedEnd();
    }
    out += text.mid(lastPos);
    return out;
}

QString formatEaHtml(QString text) {
    if (!text.contains('<')) return decodeEaEntities(std::move(text));

    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QStringLiteral("\r"), QStringLiteral("\n"));

    // Numbered lists <ol><li>...</li></ol> and bullet lists <ul><li>...</li></ul>
    static const QRegularExpression olBlockRe(QStringLiteral("<ol\\b[^>]*>(.*?)</ol>"),
                                              QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression liItemRe(QStringLiteral("<li\\b[^>]*>(.*?)</li>"),
                                             QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);

    auto replaceOrdered = [&](const QString& input) {
        QString out;
        int last = 0;
        auto it = olBlockRe.globalMatch(input);
        while (it.hasNext()) {
            const auto m = it.next();
            out += input.mid(last, m.capturedStart() - last);
            const QString body = m.captured(1);
            int idx = 1;
            auto liIt = liItemRe.globalMatch(body);
            while (liIt.hasNext()) {
                const auto lm = liIt.next();
                out += QStringLiteral("%1. %2\n").arg(idx++).arg(lm.captured(1).trimmed());
            }
            last = m.capturedEnd();
        }
        out += input.mid(last);
        return out;
    };
    text = replaceOrdered(text);

    // Remaining list items (from <ul> or unclosed lists)
    static const QRegularExpression liOpenRe(QStringLiteral("<li\\b[^>]*>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression liCloseRe(QStringLiteral("</li>"), QRegularExpression::CaseInsensitiveOption);
    text.replace(liOpenRe, QStringLiteral("• "));
    text.replace(liCloseRe, QStringLiteral("\n"));

    // Line breaks and paragraphs
    static const QRegularExpression brRe(QStringLiteral("<br\\s*/?>"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression pCloseRe(QStringLiteral("</(p|div|ul|ol)>"), QRegularExpression::CaseInsensitiveOption);
    text.replace(brRe, QStringLiteral("\n"));
    text.replace(pCloseRe, QStringLiteral("\n"));

    // Strip any remaining formatting tags (<b>, <i>, <font>, <u>, <p>, etc.)
    static const QRegularExpression anyTagRe(QStringLiteral("<[^>]+>"));
    text.remove(anyTagRe);

    text = decodeEaEntities(std::move(text));

    // Also strip any residual HTML tags that were entity-escaped (e.g. &lt;/th&gt;)
    static const QRegularExpression residualHtmlRe(
        QStringLiteral("</?(?:th|td|tr|table|tbody|thead|ol|ul|li|p|div|span|font|b|i|u|br)\\b[^>]*>"),
        QRegularExpression::CaseInsensitiveOption);
    text.remove(residualHtmlRe);

    // Clean indentation/whitespace per line and collapse excessive blank lines
    const QStringList rawLines = text.split('\n');
    QStringList cleanLines;
    for (const QString& line : rawLines) {
        const QString trimmed = line.trimmed();
        if (!trimmed.isEmpty()) cleanLines.push_back(trimmed);
    }
    return cleanLines.join(QStringLiteral("\n"));
}

QString insertCamelBreakOpportunities(const QString& text) {
    QString out;
    out.reserve(text.size() + 16);
    int tokenLen = 0;
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text[i];
        if (ch.isSpace()) {
            tokenLen = 0;
            out.append(ch);
            continue;
        }
        if (tokenLen >= 4 && i > 0 && ch.isUpper() && text[i - 1].isLower()) {
            out.append(QChar(0x200B)); // zero-width break opportunity for long CamelCase identifiers
        }
        out.append(ch);
        ++tokenLen;
    }
    return out;
}

void paintNote(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    QPainterPath sheet;
    sheet.moveTo(rect.topLeft());
    sheet.lineTo(rect.right() - NoteFold, rect.top());
    sheet.lineTo(rect.right(), rect.top() + NoteFold);
    sheet.lineTo(rect.bottomRight());
    sheet.lineTo(rect.bottomLeft());
    sheet.closeSubpath();
    paintCard(p, sheet, tonesFor(c).body, lineOr(c, withAlpha(s.warning, 180)));

    QPainterPath fold;
    fold.moveTo(rect.right() - NoteFold, rect.top());
    fold.lineTo(rect.right() - NoteFold, rect.top() + NoteFold);
    fold.lineTo(rect.right(), rect.top() + NoteFold);
    fold.closeSubpath();
    p->fillPath(fold, s.surfaceHigh);
    p->drawPath(fold);

    const QString body = insertCamelBreakOpportunities(formatEaHtml(c.notes.isEmpty() ? c.name : c.notes));
    const QRectF textRect = rect.adjusted(8.0, 6.0, -8.0 - NoteFold * 0.4, -6.0);
    QFont noteFont = M3Typography::bodyMedium();
    if (rect.width() < 150.0) noteFont.setPixelSize(10);
    drawAutoFitText(p, textRect, body, noteFont, inkOn(c, s.onSurfaceVariant),
                    Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, 8);
}

void paintBoundary(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    QPainterPath frame;
    frame.addRoundedRect(rect, CornerRadius, CornerRadius);
    p->fillPath(frame, fillOr(c, withAlpha(s.surfaceContainer, 42)));
    p->setPen(QPen(lineOr(c, withAlpha(s.outline, 190)), 1.4, Qt::SolidLine));
    p->setBrush(Qt::NoBrush);
    p->drawPath(frame);

    const QString title = decodeEaEntities(c.name);
    if (!title.isEmpty()) {
        drawCentered(p, QRectF(rect.left() + PadX, rect.top() + PadY, rect.width() - 2 * PadX, NameLineH),
                     title, M3Typography::titleSmall(), inkOn(c, s.onSurfaceVariant));
    }
}

void paintText(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const QString body = decodeEaEntities(c.notes.isEmpty() ? c.name : c.notes);
    p->setFont(M3Typography::titleSmall());
    p->setPen(s.onSurfaceVariant);
    p->drawText(rect.adjusted(4, 2, -4, -2), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, body);
}

void paintUseCase(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const Tones t = tonesFor(c);
    paintCard(p, outlinePath(rect, c.type), t.body, t.accent);
    const qreal mx = std::max(8.0, rect.width() * 0.11);
    const qreal my = std::max(5.0, rect.height() * 0.10);
    QRectF text = rect.adjusted(mx, my, -mx, -my);
    if (!c.stereotype.isEmpty()) {
        drawCentered(p, QRectF(text.left(), text.top(), text.width(), StereotypeLineH),
                     guillemets(c.stereotype), M3Typography::labelMedium(), inkOn(c, ea::gui::m3().tertiary));
        text.setTop(text.top() + StereotypeLineH);
    }
    QFont ucFont = M3Typography::titleSmall();
    ucFont.setPixelSize(11);
    drawAutoFitText(p, text, decodeEaEntities(c.name), ucFont, inkOn(c, ea::gui::m3().onSurface),
                    Qt::AlignCenter | Qt::TextWordWrap, 7);
}

void paintActor(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const Tones t = tonesFor(c);
    paintCard(p, outlinePath(rect, c.type), t.body, withAlpha(t.accent, 160));

    constexpr qreal HeadR = 9, BodyLen = 19, ArmY = 7, ArmHalf = 12, LegDx = 10, LegLen = 14;
    const qreal cx = rect.center().x();
    const qreal headY = rect.top() + PadY + HeadR + 2;
    p->setPen(QPen(t.accent, 2.0, Qt::SolidLine, Qt::RoundCap));
    p->setBrush(t.body);
    p->drawEllipse(QPointF(cx, headY), HeadR, HeadR);
    const qreal neck = headY + HeadR, hip = neck + BodyLen;
    p->drawLine(QPointF(cx, neck), QPointF(cx, hip));
    p->drawLine(QPointF(cx - ArmHalf, neck + ArmY), QPointF(cx + ArmHalf, neck + ArmY));
    p->drawLine(QPointF(cx, hip), QPointF(cx - LegDx, hip + LegLen));
    p->drawLine(QPointF(cx, hip), QPointF(cx + LegDx, hip + LegLen));

    p->setFont(M3Typography::titleSmall());
    p->setPen(inkOn(c, ea::gui::m3().onSurface));
    const qreal labelW = std::max(rect.width() - M3Spacing::Small, 110.0);
    const qreal labelH = std::max(rect.bottom() - hip - LegLen - M3Spacing::ExtraSmall, 32.0);
    const QRectF nameRect(cx - labelW / 2.0, hip + LegLen + M3Spacing::ExtraSmall, labelW, labelH);
    p->drawText(nameRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, decodeEaEntities(c.name));
}

void paintComponent(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const Tones t = tonesFor(c);
    paintCard(p, outlinePath(rect, c.type), t.body, t.accent);

    // UML component glyph, top right
    constexpr qreal GlyphW = 16, GlyphH = 20, TabW = 7, TabH = 4, TabOut = 4;
    const QRectF glyph(rect.right() - PadX - GlyphW, rect.top() + PadY, GlyphW, GlyphH);
    p->setPen(QPen(t.accent, 1.2));
    p->setBrush(ea::gui::m3().surfaceHigh);
    p->drawRoundedRect(glyph, 2, 2);
    p->drawRect(QRectF(glyph.left() - TabOut, glyph.top() + 3, TabW, TabH));
    p->drawRect(QRectF(glyph.left() - TabOut, glyph.top() + 11, TabW, TabH));

    const qreal textRight = rect.width() - 2 * PadX - GlyphW - TabOut;
    qreal top = rect.top() + PadY;
    if (!c.stereotype.isEmpty()) {
        drawCentered(p, QRectF(rect.left() + PadX, top, textRight, StereotypeLineH), guillemets(c.stereotype),
                     M3Typography::labelMedium(), inkOn(c, ea::gui::m3().tertiary));
        top += StereotypeLineH;
    }
    p->setFont(M3Typography::titleMedium());
    p->setPen(inkOn(c, ea::gui::m3().onPrimaryContainer));
    p->drawText(QRectF(rect.left() + PadX, top, textRight, rect.bottom() - top - PadY),
                Qt::AlignCenter | Qt::TextWordWrap, c.name);
}

// UML 2.5.1 Artifact (§19.3): rectangle with folded-corner document glyph in top-right and «artifact» stereotype
void paintArtifact(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const Tones t = tonesFor(c);
    QPainterPath card;
    card.addRoundedRect(rect, 8.0, 8.0);
    paintCard(p, card, t.body, t.accent);

    // Folded-corner document glyph in top-right
    constexpr qreal DocW = 14.0, DocH = 18.0, Fold = 5.0;
    const QRectF doc(rect.right() - PadX - DocW + 2.0, rect.top() + PadY, DocW, DocH);
    QPainterPath sheet;
    sheet.moveTo(doc.topLeft());
    sheet.lineTo(doc.right() - Fold, doc.top());
    sheet.lineTo(doc.right(), doc.top() + Fold);
    sheet.lineTo(doc.bottomRight());
    sheet.lineTo(doc.bottomLeft());
    sheet.closeSubpath();
    p->setPen(QPen(t.accent, 1.2));
    p->setBrush(s.surfaceHigh);
    p->drawPath(sheet);
    p->drawLine(QPointF(doc.right() - Fold, doc.top()), QPointF(doc.right() - Fold, doc.top() + Fold));
    p->drawLine(QPointF(doc.right() - Fold, doc.top() + Fold), QPointF(doc.right(), doc.top() + Fold));
    // Mini document lines inside glyph
    p->setPen(QPen(withAlpha(t.accent, 170), 1.0));
    p->drawLine(QPointF(doc.left() + 3.0, doc.top() + 9.0), QPointF(doc.right() - 3.0, doc.top() + 9.0));
    p->drawLine(QPointF(doc.left() + 3.0, doc.top() + 13.0), QPointF(doc.right() - 4.0, doc.top() + 13.0));

    const QString stereo = c.stereotype.isEmpty() ? QStringLiteral("artifact") : c.stereotype;
    const qreal textW = std::max(28.0, rect.width() - 2 * PadX - DocW - 2.0);
    qreal y = rect.top() + PadY;
    drawCentered(p, QRectF(rect.left() + PadX, y, textW, StereotypeLineH), guillemets(stereo),
                 M3Typography::labelMedium(), t.accent);
    y += StereotypeLineH + 1.0;

    const bool hasFeatures = !c.attributes.empty() || !c.operations.empty();
    const qreal nameH = hasFeatures ? 24.0 : std::max(18.0, rect.bottom() - y - PadY);
    QFont nameFont = M3Typography::titleSmall();
    nameFont.setBold(true);
    drawAutoFitText(p, QRectF(rect.left() + PadX, y, textW, nameH), decodeEaEntities(c.name),
                    nameFont, inkOn(c, s.onSurface), Qt::AlignCenter | Qt::TextWordWrap, 8);

    if (hasFeatures) {
        qreal fy = y + nameH + 2.0;
        paintCompartmentLine(p, rect, fy);
        if (!c.attributes.empty()) fy = paintFeatures(p, rect, fy, c.attributes, s.onSurfaceVariant, true, uniformInk(c));
        if (!c.operations.empty() && fy + 16.0 <= rect.bottom()) {
            paintCompartmentLine(p, rect, fy);
            paintFeatures(p, rect, fy, c.operations, s.onSurface, true, uniformInk(c));
        }
    }
}

// UML 2.5.1 Node / Device / ExecutionEnvironment (§19.2): 3D isometric cube with shaded top & right faces
void paintDeploymentNode(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const Tones t = tonesFor(c);
    const qreal d = std::clamp(std::min(rect.width(), rect.height()) * 0.14, 10.0, 16.0);

    const QRectF front(rect.left(), rect.top() + d, std::max(16.0, rect.width() - d), std::max(16.0, rect.height() - d));
    QPolygonF topFace;
    topFace << QPointF(front.left(), front.top())
            << QPointF(front.left() + d, rect.top())
            << QPointF(rect.right(), rect.top())
            << QPointF(front.right(), front.top());
    QPolygonF rightFace;
    rightFace << QPointF(front.right(), front.top())
              << QPointF(rect.right(), rect.top())
              << QPointF(rect.right(), rect.bottom() - d)
              << QPointF(front.right(), front.bottom());

    // Soft shadow under cube
    p->fillRect(front.translated(2.0, ShadowOffsetY), s.shadow);

    const int bodyAlpha = c.isContainer ? 130 : 255;
    p->setPen(QPen(t.accent, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(withAlpha(c.fill ? c.fill->lighter(118) : s.surfaceHigh, bodyAlpha));
    p->drawPolygon(topFace);
    p->setBrush(withAlpha(mix(t.body, s.surfaceLowest, 0.35), bodyAlpha));
    p->drawPolygon(rightFace);
    p->setBrush(withAlpha(t.body, bodyAlpha));
    p->drawRect(front);

    // Distinct hardware monitor/server badge on Device nodes
    qreal rightReserve = 8.0;
    if (c.type == ObjectType::Device && front.width() >= 84.0) {
        rightReserve = 26.0;
        const QRectF mon(front.right() - 22.0, front.top() + 7.0, 15.0, 10.0);
        p->setPen(QPen(t.accent, 1.2));
        p->setBrush(s.surfaceHigh);
        p->drawRoundedRect(mon, 1.5, 1.5);
        p->drawLine(QPointF(mon.center().x(), mon.bottom()), QPointF(mon.center().x(), mon.bottom() + 3.0));
        p->drawLine(QPointF(mon.left() + 3.0, mon.bottom() + 3.0), QPointF(mon.right() - 3.0, mon.bottom() + 3.0));
    }

    QString stereo = c.stereotype;
    if (stereo.isEmpty()) {
        if (c.type == ObjectType::Device) stereo = QStringLiteral("device");
        else if (c.type == ObjectType::ExecutionEnvironment) stereo = QStringLiteral("executionEnvironment");
    }

    qreal y = front.top() + 6.0;
    const qreal availW = std::max(24.0, front.width() - 10.0 - rightReserve);
    if (!stereo.isEmpty()) {
        drawCentered(p, QRectF(front.left() + 6.0, y, availW, StereotypeLineH), guillemets(stereo),
                     M3Typography::labelMedium(), t.accent);
        y += StereotypeLineH + 1.0;
    }

    QFont nameFont = M3Typography::titleSmall();
    nameFont.setBold(true);
    const qreal nameH = c.isContainer ? std::min(28.0, front.bottom() - y - 4.0)
                                      : std::max(18.0, front.bottom() - y - 6.0);
    const int align = c.isContainer ? (Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap)
                                    : (Qt::AlignCenter | Qt::TextWordWrap);
    drawAutoFitText(p, QRectF(front.left() + 6.0, y, availW, nameH), decodeEaEntities(c.name),
                    nameFont, inkOn(c, s.onSurface), align, 8);
}

// UML 2.5.1 State (§14.2): rounded pill rectangle with header and optional internal activities
void paintState(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const Tones t = tonesFor(c);
    const qreal rad = std::min(18.0, std::min(rect.width(), rect.height()) * 0.35);
    QPainterPath pill;
    pill.addRoundedRect(rect, rad, rad);
    paintCard(p, pill, t.body, t.accent);

    const bool hasInternals = !c.attributes.empty() || !c.operations.empty();
    const qreal hh = hasInternals ? 28.0 : rect.height();
    QFont nameFont = M3Typography::titleSmall();
    nameFont.setBold(true);
    drawAutoFitText(p, QRectF(rect.left() + 8.0, rect.top() + 3.0, rect.width() - 16.0, hh - 6.0),
                    decodeEaEntities(c.name), nameFont, inkOn(c, s.onSurface), Qt::AlignCenter | Qt::TextWordWrap, 8);
    if (hasInternals) {
        paintCompartmentLine(p, rect, rect.top() + hh);
        qreal y = rect.top() + hh;
        if (!c.attributes.empty()) y = paintFeatures(p, rect, y, c.attributes, s.onSurfaceVariant, true, uniformInk(c));
        if (!c.operations.empty() && y + 14.0 <= rect.bottom()) paintFeatures(p, rect, y, c.operations, s.onSurface, true, uniformInk(c));
    }
}

void paintPort(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const Tones t = tonesFor(c);
    paintCard(p, outlinePath(rect, c.type), t.body, t.accent);
    if (c.name.isEmpty()) return;
    constexpr qreal LabelOverhang = 20, LabelH = 16;
    drawCentered(p, QRectF(rect.left() - LabelOverhang, rect.bottom() + 2, rect.width() + 2 * LabelOverhang, LabelH),
                 c.name, M3Typography::labelMedium(), ea::gui::m3().onSurfaceVariant);
}

void paintLabelBelow(QPainter* p, const QRectF& rect, const QString& text, qreal minWidth = 112.0) {
    const QString clean = decodeEaEntities(text).trimmed();
    if (clean.isEmpty()) return;
    const qreal w = std::max(rect.width() + 40.0, minWidth);
    const QRectF labelRect(rect.center().x() - w / 2.0, rect.bottom() + 3.0, w, 54.0);
    QFont f = M3Typography::labelMedium();
    f.setPointSizeF(8.5);
    p->setFont(f);
    p->setPen(ea::gui::m3().onSurface);
    p->drawText(labelRect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, clean);
}

void paintInitialNode(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const qreal d = std::min(rect.width(), rect.height());
    const QRectF circle(rect.center().x() - d / 2.0, rect.center().y() - d / 2.0, d, d);
    p->setPen(QPen(lineOr(c, s.primary), 1.5));
    p->setBrush(fillOr(c, s.onSurface));
    p->drawEllipse(circle);
    paintLabelBelow(p, rect, c.name, 90.0);
}

void paintFinalState(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const qreal d = std::min(rect.width(), rect.height());
    const QRectF outer(rect.center().x() - d / 2.0, rect.center().y() - d / 2.0, d, d);
    p->setPen(QPen(lineOr(c, s.onSurface), 1.8));
    p->setBrush(fillOr(c, s.surfaceLow));
    p->drawEllipse(outer);
    if (c.ntype == 102) {
        // FlowFinal: circle with diagonal X
        const qreal r = d * 0.34;
        const QPointF ctr = outer.center();
        p->drawLine(ctr + QPointF(-r, -r), ctr + QPointF(r, r));
        p->drawLine(ctr + QPointF(-r, r), ctr + QPointF(r, -r));
    } else {
        // ActivityFinal / FinalState: bullseye
        const qreal inset = std::max(3.0, d * 0.24);
        p->setPen(Qt::NoPen);
        p->setBrush(lineOr(c, s.onSurface)); // the bullseye follows the outline color
        p->drawEllipse(outer.adjusted(inset, inset, -inset, -inset));
    }
    paintLabelBelow(p, rect, c.name, 90.0);
}

void paintDiamond(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    QPolygonF poly;
    poly << QPointF(rect.center().x(), rect.top())
         << QPointF(rect.right(), rect.center().y())
         << QPointF(rect.center().x(), rect.bottom())
         << QPointF(rect.left(), rect.center().y());
    QPainterPath path;
    path.addPolygon(poly);
    path.closeSubpath();
    paintCard(p, path, fillOr(c, s.surfaceContainer), lineOr(c, s.warning));
    paintLabelBelow(p, rect, c.name, 90.0);
}

// UML synchronization bar as PlantUML draws it: solid, thin, along the long side of the box
void paintForkJoinBar(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto bar = ea::symbols::sync_bar({rect.x(), rect.y(), rect.width(), rect.height()});
    QPainterPath path;
    path.addRoundedRect(QRectF(bar.x, bar.y, bar.width, bar.height), ea::symbols::SyncBarCornerRadius,
                        ea::symbols::SyncBarCornerRadius);
    p->fillPath(path, fillOr(c, lineOr(c, ea::gui::m3().onSurface))); // a bar has one color: fill, else outline
    paintLabelBelow(p, rect, c.name, 80.0);
}

void paintActionOrActivity(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const bool isContainerActivity = (c.type == ObjectType::Activity && c.isContainer);
    const qreal radius = std::min(16.0, std::min(rect.width(), rect.height()) * 0.35);
    QPainterPath pill;
    pill.addRoundedRect(rect, radius, radius);

    if (isContainerActivity) {
        p->fillPath(pill, withAlpha(fillOr(c, s.surfaceContainer), 72));
        p->setPen(QPen(lineOr(c, withAlpha(s.primary, 200)), 1.4));
        p->setBrush(Qt::NoBrush);
        p->drawPath(pill);

        const QRectF titleRect(rect.left() + 6.0, rect.top() + 3.0, rect.width() - 12.0, std::min(28.0, rect.height() * 0.30));
        QFont titleFont = M3Typography::labelMedium();
        titleFont.setBold(true);
        drawAutoFitText(p, titleRect, decodeEaEntities(c.name), titleFont, s.onSurface,
                        Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, 8);
        return;
    }

    const QColor border = (c.type == ObjectType::ExceptionHandler) ? s.warning : s.primary;
    paintCard(p, pill, fillOr(c, s.surfaceContainer), lineOr(c, border));
    QRectF textRect = rect.adjusted(6.0, 4.0, -6.0, -4.0);
    if (!c.stereotype.isEmpty()) {
        drawCentered(p, QRectF(textRect.left(), textRect.top(), textRect.width(), 12.0),
                     guillemets(c.stereotype), M3Typography::labelMedium(), inkOn(c, s.tertiary));
        textRect.setTop(textRect.top() + 12.0);
    }
    QFont font = M3Typography::labelMedium();
    font.setPixelSize(11);
    const QString text = insertCamelBreakOpportunities(decodeEaEntities(c.name));
    drawAutoFitText(p, textRect, text, font, inkOn(c, s.onSurface), Qt::AlignCenter | Qt::TextWordWrap, 7);
}

void paintObjectNode(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const bool isPin = (rect.width() <= 28.0 && rect.height() <= 28.0);
    QPainterPath box;
    box.addRoundedRect(rect, isPin ? 2.0 : 5.0, isPin ? 2.0 : 5.0);
    p->fillPath(box, fillOr(c, isPin ? s.surfaceHigh : s.surfaceContainer));
    p->setPen(QPen(lineOr(c, isPin ? s.warning : s.primary), isPin ? 1.4 : 1.2));
    p->setBrush(Qt::NoBrush);
    p->drawPath(box);

    const QString text = decodeEaEntities(c.name).trimmed();
    if (text.isEmpty()) return;
    if (isPin) {
        paintLabelBelow(p, rect, text, 72.0);
    } else {
        QFont font = M3Typography::labelMedium();
        drawAutoFitText(p, rect.adjusted(4.0, 3.0, -4.0, -3.0), text, font, inkOn(c, s.onSurface),
                        Qt::AlignCenter | Qt::TextWordWrap, 7);
    }
}

void paintActivityPartition(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    constexpr qreal HeaderH = 26.0;
    QPainterPath frame;
    frame.addRoundedRect(rect, 8.0, 8.0);
    p->fillPath(frame, withAlpha(fillOr(c, s.surfaceContainer), c.fill ? 70 : 34));

    const QRectF header(rect.left(), rect.top(), rect.width(), std::min(HeaderH, rect.height()));
    p->save();
    p->setClipPath(frame);
    p->fillRect(header, c.fill ? *c.fill : withAlpha(s.surfaceHigh, 120));
    p->restore();

    p->setPen(QPen(lineOr(c, withAlpha(s.secondary, 195)), 1.4));
    p->setBrush(Qt::NoBrush);
    p->drawPath(frame);
    p->drawLine(QPointF(rect.left(), header.bottom()), QPointF(rect.right(), header.bottom()));

    drawCentered(p, header.adjusted(8.0, 0.0, -8.0, 0.0), decodeEaEntities(c.name),
                 M3Typography::titleSmall(), inkOn(c, s.onSurface));
}

void paintEvent(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const qreal notch = std::min(16.0, rect.width() * 0.24);
    QPolygonF poly;
    if (c.ntype == 1) {
        // AcceptEventAction: concave notch on the left
        poly << rect.topLeft()
             << rect.topRight()
             << rect.bottomRight()
             << rect.bottomLeft()
             << QPointF(rect.left() + notch, rect.center().y());
    } else {
        // SendSignalAction: convex arrow point on the right
        poly << rect.topLeft()
             << QPointF(rect.right() - notch, rect.top())
             << QPointF(rect.right(), rect.center().y())
             << QPointF(rect.right() - notch, rect.bottom())
             << rect.bottomLeft();
    }
    QPainterPath path;
    path.addPolygon(poly);
    path.closeSubpath();
    paintCard(p, path, fillOr(c, s.surfaceContainer), lineOr(c, s.warning));

    QRectF textRect = (c.ntype == 1)
                          ? rect.adjusted(notch + 1.0, 3.0, -2.0, -3.0)
                          : rect.adjusted(3.0, 3.0, -notch - 1.0, -3.0);
    QFont evFont = M3Typography::labelMedium();
    evFont.setPointSizeF(7.5);
    p->setFont(evFont);
    p->setPen(inkOn(c, s.onSurface));
    p->drawText(textRect, Qt::AlignCenter | Qt::TextWordWrap | Qt::TextWrapAnywhere, decodeEaEntities(c.name));
}

void paintPackage(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const auto& s = ea::gui::m3();
    const qreal tabH = std::min(22.0, rect.height() * 0.28);
    const qreal tabW = std::clamp(rect.width() * 0.42, 46.0, 120.0);
    const bool largeContainer = c.isContainer || (rect.width() >= 260.0 && rect.height() >= 180.0);

    QPainterPath tab;
    tab.addRoundedRect(QRectF(rect.left(), rect.top(), tabW, tabH + 4.0), 6.0, 6.0);
    QPainterPath body;
    body.addRoundedRect(QRectF(rect.left(), rect.top() + tabH, rect.width(), rect.height() - tabH), 8.0, 8.0);

    p->fillPath(tab, withAlpha(c.fill ? c.fill->darker(108) : s.surfaceHigh, largeContainer ? 130 : 230));
    p->fillPath(body, withAlpha(fillOr(c, s.surface), largeContainer ? 75 : 235));
    p->setPen(QPen(lineOr(c, s.secondary), 1.2));
    p->setBrush(Qt::NoBrush);
    p->drawPath(tab);
    p->drawPath(body);

    const QRectF titleRect(rect.left() + 8.0, rect.top() + tabH + 4.0, rect.width() - 16.0,
                           largeContainer ? 22.0 : (rect.height() - tabH - 8.0));
    p->setFont(M3Typography::titleSmall());
    p->setPen(inkOn(c, s.onSurface));
    p->drawText(titleRect, (largeContainer ? (Qt::AlignLeft | Qt::AlignTop) : Qt::AlignCenter) | Qt::TextWordWrap,
                decodeEaEntities(c.name));
}

bool paintRobustnessIcon(QPainter* p, const QRectF& rect, const SymbolContent& c) {
    const QString st = c.stereotype.trimmed().toLower();
    if (st != "boundary" && st != "control" && st != "entity") return false;
    if (!c.attributes.empty() || !c.operations.empty()) return false;

    const auto& s = ea::gui::m3();
    const qreal glyphH = std::max(24.0, std::min(rect.height() * 0.66, rect.width() * 0.78));
    const qreal r = glyphH * 0.44;
    const qreal cx = rect.center().x() + (st == "boundary" ? r * 0.25 : 0.0);
    const qreal cy = rect.top() + r + 5.0;

    if (st == "boundary") {
        // ⊢○ Boundary icon (UI / interface)
        const QColor accent = lineOr(c, s.primary);
        p->setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
        p->setBrush(fillOr(c, s.surfaceContainer));
        const qreal barX = cx - r - std::max(7.0, r * 0.55);
        p->drawLine(QPointF(barX, cy - r * 0.85), QPointF(barX, cy + r * 0.85));
        p->drawLine(QPointF(barX, cy), QPointF(cx - r, cy));
        p->drawEllipse(QPointF(cx, cy), r, r);
    } else if (st == "control") {
        // ↻ Control icon (controller / logic)
        const QColor accent = lineOr(c, s.warning);
        p->setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
        p->setBrush(fillOr(c, s.surfaceContainer));
        p->drawEllipse(QPointF(cx, cy), r, r);
        const QPointF top(cx, cy - r);
        p->drawLine(top, top + QPointF(5.5, -4.5));
        p->drawLine(top, top + QPointF(5.5, 4.5));
    } else {
        // ◯̲ Entity icon (domain data)
        const QColor accent = lineOr(c, s.success);
        p->setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap));
        p->setBrush(fillOr(c, s.surfaceContainer));
        p->drawEllipse(QPointF(cx, cy), r, r);
        p->drawLine(QPointF(cx - r * 1.15, cy + r + 2.0), QPointF(cx + r * 1.15, cy + r + 2.0));
    }

    // Label below the robustness glyph with camelCase break opportunities so long controller names never clip
    const QString rawName = decodeEaEntities(c.name).trimmed();
    const bool multiWord = rawName.contains(' ');
    const qreal labelW = multiWord ? std::max(rect.width() + 68.0, 122.0) : std::max(rect.width() + 115.0, 168.0);
    const qreal labelTop = cy + r + 5.0;
    const QRectF labelRect(rect.center().x() - labelW / 2.0, labelTop, labelW, 88.0);
    QFont robFont = M3Typography::labelMedium();
    robFont.setPixelSize(10);
    const QString labelText = insertCamelBreakOpportunities(rawName);
    drawAutoFitText(p, labelRect, labelText, robFont, s.onSurface,
                    Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, 8);
    return true;
}

} // namespace

void paintSymbol(QPainter* painter, const QRectF& rect, const SymbolContent& content) {
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    if ((content.type == ObjectType::Object || content.type == ObjectType::Class) &&
        paintRobustnessIcon(painter, rect, content)) {
        return;
    }
    switch (content.type) {
        case ObjectType::Note: paintNote(painter, rect, content); break;
        case ObjectType::Boundary: paintBoundary(painter, rect, content); break;
        case ObjectType::Text: paintText(painter, rect, content); break;
        case ObjectType::UseCase: paintUseCase(painter, rect, content); break;
        case ObjectType::Actor: paintActor(painter, rect, content); break;
        case ObjectType::Component: paintComponent(painter, rect, content); break;
        case ObjectType::Artifact: paintArtifact(painter, rect, content); break;
        case ObjectType::Node:
        case ObjectType::Device:
        case ObjectType::ExecutionEnvironment: paintDeploymentNode(painter, rect, content); break;
        case ObjectType::State:
        case ObjectType::StateMachine: paintState(painter, rect, content); break;
        case ObjectType::Port: paintPort(painter, rect, content); break;
        case ObjectType::Package: paintPackage(painter, rect, content); break;
        case ObjectType::InitialNode: paintInitialNode(painter, rect, content); break;
        case ObjectType::FinalState: paintFinalState(painter, rect, content); break;
        case ObjectType::Decision:
        case ObjectType::MergeNode: paintDiamond(painter, rect, content); break;
        case ObjectType::ForkNode:
        case ObjectType::JoinNode: paintForkJoinBar(painter, rect, content); break;
        case ObjectType::Action:
        case ObjectType::Activity:
        case ObjectType::ExceptionHandler: paintActionOrActivity(painter, rect, content); break;
        case ObjectType::ObjectNode: paintObjectNode(painter, rect, content); break;
        case ObjectType::ActivityPartition: paintActivityPartition(painter, rect, content); break;
        case ObjectType::Event: paintEvent(painter, rect, content); break;
        default: paintClassifier(painter, rect, content); break;
    }
}

void paintSelectionGlow(QPainter* painter, const QRectF& rect, ObjectType type, bool selected, qreal hover) {
    if (!selected && hover <= 0.01) return;
    constexpr qreal RingGap = 3.0, AuraWidth = 5.0, SelectedWidth = 1.8, HoverWidth = 1.2;
    constexpr int AuraAlpha = 45;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setBrush(Qt::NoBrush);
    const QRectF ring = rect.adjusted(-RingGap, -RingGap, RingGap, RingGap);
    QPainterPath path;
    if (type == ObjectType::UseCase) {
        path.addEllipse(ring);
    } else {
        path.addRoundedRect(ring, CornerRadius + RingGap, CornerRadius + RingGap);
    }

    const auto g = ea::gui::DarkTheme::geminiGradient();
    if (selected) {
        painter->setPen(QPen(withAlpha(g.start, AuraAlpha), AuraWidth));
        painter->drawPath(path);
    }
    QLinearGradient gemini(ring.topLeft(), ring.bottomRight());
    gemini.setColorAt(0.0, g.start);
    gemini.setColorAt(0.5, g.middle);
    gemini.setColorAt(1.0, g.end);
    painter->setOpacity(selected ? 1.0 : hover);
    painter->setPen(QPen(QBrush(gemini), selected ? SelectedWidth : HoverWidth));
    painter->drawPath(path);
    painter->restore();
}

void paintHandles(QPainter* painter, const std::vector<QPointF>& centers) {
    constexpr qreal Radius = 4.5;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(ea::gui::m3().surfaceLowest, 1.5));
    painter->setBrush(ea::gui::m3().primary);
    for (const auto& c : centers) painter->drawEllipse(c, Radius, Radius);
    painter->restore();
}

} // namespace uml_symbols
