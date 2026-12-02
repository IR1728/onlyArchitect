#include "M3Icons.hpp"
#include "DarkTheme.hpp"

#include <QAbstractButton>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHash>
#include <QIconEngine>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include <QTextStream>

#include <algorithm>

static void ensureOnlyArchitectIconsResource() {
    static const bool initialized = []() {
        Q_INIT_RESOURCE(icons);
        return true;
    }();
    (void)initialized;
}

namespace ea::gui {

namespace {

constexpr qreal HighDpi = 2.0;

#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
// Axis values of the Material Symbols variable font (M3 defaults: weight 400, grade 0)
constexpr float RegularWeight = 400.0f;
constexpr float NeutralGrade = 0.0f;
constexpr float OpticalSizeMin = 20.0f;
constexpr float OpticalSizeMax = 48.0f;
#endif

enum class Fill { Outlined, Filled };

// ---------------------------------------------------------------------------------------------
// Material Symbols Rounded variable font + its codepoints table (gui/resources/fonts)
// ---------------------------------------------------------------------------------------------
class SymbolFont {
public:
    static const SymbolFont& instance() {
        static const SymbolFont font;
        return font;
    }

    bool isLoaded() const { return !m_family.isEmpty() && !m_codepoints.isEmpty(); }
    const QString& family() const { return m_family; }
    QString directory() const { return m_directory; }

    char32_t codepoint(const QString& symbol) const { return m_codepoints.value(symbol, 0); }

private:
    static constexpr auto FontFile = "MaterialSymbolsRounded.ttf";
    static constexpr auto CodepointsFile = "MaterialSymbolsRounded.codepoints";

    SymbolFont() {
        ensureOnlyArchitectIconsResource();
        for (const QString& dir : candidateDirectories()) {
            if (load(dir)) return;
        }
    }

    static QStringList candidateDirectories() {
        QStringList dirs;
        if (const QString env = qEnvironmentVariable("ONLYARCHITECT_FONT_DIR"); !env.isEmpty()) dirs << env;
        if (QCoreApplication::instance()) {
            const QString app = QCoreApplication::applicationDirPath();
            dirs << app + QStringLiteral("/fonts")
                 << app + QStringLiteral("/../fonts")
                 << app + QStringLiteral("/../Resources/fonts")
                 << app + QStringLiteral("/../share/onlyarchitect/fonts");
        }
        return dirs;
    }

    bool load(const QString& dir) {
        const QDir base(dir);
        QHash<QString, char32_t> codepoints = readCodepoints(base.filePath(QString::fromLatin1(CodepointsFile)));
        if (codepoints.isEmpty()) return false;

        const int id = QFontDatabase::addApplicationFont(base.filePath(QString::fromLatin1(FontFile)));
        if (id < 0) return false;
        const QStringList families = QFontDatabase::applicationFontFamilies(id);
        if (families.isEmpty()) return false;

        m_family = families.first();
        m_codepoints = std::move(codepoints);
        m_directory = base.absolutePath();
        return true;
    }

    // One "name hex" pair per line, e.g. "search e8b6"
    static QHash<QString, char32_t> readCodepoints(const QString& path) {
        QHash<QString, char32_t> table;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) return table;
        constexpr int ExpectedSymbols = 4400;
        table.reserve(ExpectedSymbols);
        QTextStream in(&file);
        QString name, hex;
        while (!in.atEnd()) {
            in >> name >> hex;
            bool ok = false;
            const uint value = hex.toUInt(&ok, 16);
            if (ok && !name.isEmpty()) table.insert(name, static_cast<char32_t>(value));
        }
        return table;
    }

    QString m_family;
    QString m_directory;
    QHash<QString, char32_t> m_codepoints;
};

QPixmap transparentPixmap(int size, qreal dpr = HighDpi) {
    QPixmap pixmap(QSize(size, size) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    return pixmap;
}

QFont symbolFont(int size, Fill fill) {
    QFont font(SymbolFont::instance().family());
    font.setPixelSize(size);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    font.setVariableAxis(QFont::Tag("FILL"), fill == Fill::Filled ? 1.0f : 0.0f);
    font.setVariableAxis(QFont::Tag("wght"), RegularWeight);
    font.setVariableAxis(QFont::Tag("GRAD"), NeutralGrade);
    font.setVariableAxis(QFont::Tag("opsz"), std::clamp(static_cast<float>(size), OpticalSizeMin, OpticalSizeMax));
#else
    (void)fill;
#endif
    return font;
}

QPixmap renderGlyph(char32_t codepoint, const QColor& color, int size, Fill fill, qreal dpr = HighDpi) {
    QPixmap pixmap = transparentPixmap(size, dpr);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.setFont(symbolFont(size, fill));
    painter.setPen(color);
    painter.drawText(QRectF(0, 0, size, size), Qt::AlignCenter, QString::fromUcs4(&codepoint, 1));
    return pixmap;
}

// Fallback when the font is not installed: the bundled 24 px SVGs (outlined only)
QString svgPath(const QString& symbol) { return QStringLiteral(":/icons/m3/%1.svg").arg(symbol); }

QPixmap renderSvg(const QString& symbol, const QColor& color, int size, qreal dpr = HighDpi) {
    QFile file(svgPath(symbol));
    if (!file.open(QIODevice::ReadOnly)) return {};
    QByteArray svg = file.readAll();
    // Material Symbols carry no fill (black by default): give the root element the tint
    svg.replace("<svg ", "<svg fill=\"" + color.name().toLatin1() + "\" ");

    QPixmap pixmap = transparentPixmap(size, dpr);
    QSvgRenderer renderer(svg);
    QPainter painter(&pixmap);
    renderer.render(&painter, QRectF(0, 0, size, size));
    return pixmap;
}

QPixmap renderSymbol(const QString& symbol, const QColor& color, int size, Fill fill, qreal dpr = HighDpi) {
    const SymbolFont& font = SymbolFont::instance();
    if (font.isLoaded()) {
        if (const char32_t cp = font.codepoint(symbol)) return renderGlyph(cp, color, size, fill, dpr);
    }
    return renderSvg(symbol, color, size, dpr);
}

// Renders the symbol whenever Qt asks for it, with the colors of the scheme active at that moment:
// icons follow a theme change (light / dark / seed) without the widgets that hold them doing
// anything but repaint. The tint is a token name when the caller's color is one, else fixed.
class SymbolIconEngine : public QIconEngine {
public:
    SymbolIconEngine(QString symbol, QString token, QColor fixed)
        : m_symbol(std::move(symbol)), m_token(std::move(token)), m_fixed(std::move(fixed)) {}

    QIconEngine* clone() const override { return new SymbolIconEngine(m_symbol, m_token, m_fixed); }
    QString key() const override { return QStringLiteral("m3symbol"); }
    bool isNull() override { return false; }
    QList<QSize> availableSizes(QIcon::Mode, QIcon::State) override {
        return {QSize(M3Icons::SmallSize, M3Icons::SmallSize), QSize(M3Icons::LargeSize, M3Icons::LargeSize)};
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override { return scaledPixmap(size, mode, state, 1.0); }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        const int side = std::max(1, std::min(size.width(), size.height()));
        const auto [color, fill] = look(mode, state);
        const QString cacheKey = QStringLiteral("%1|%2|%3|%4").arg(side).arg(scale).arg(color.rgba()).arg(int(fill));
        if (auto it = m_cache.constFind(cacheKey); it != m_cache.constEnd()) return *it;
        if (m_cache.size() > 64) m_cache.clear(); // old themes
        QPixmap pm = renderSymbol(m_symbol, color, side, fill, std::max<qreal>(scale, 1.0));
        m_cache.insert(cacheKey, pm);
        return pm;
    }

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal dpr = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
        const QPixmap pm = scaledPixmap(rect.size(), mode, state, dpr);
        const QSize logical = (QSizeF(pm.size()) / pm.devicePixelRatio()).toSize();
        painter->drawPixmap(QRect(rect.center() - QPoint(logical.width() / 2, logical.height() / 2), logical), pm);
    }

private:
    // M3: outlined at rest, filled once checked / selected (the FILL axis of the variable font)
    std::pair<QColor, Fill> look(QIcon::Mode mode, QIcon::State state) const {
        const auto& scheme = m3();
        if (mode == QIcon::Disabled) return {scheme.onSurfaceDisabled, Fill::Outlined};
        if (state == QIcon::On) return {scheme.primary, Fill::Filled};
        if (mode == QIcon::Active) return {scheme.primary, Fill::Outlined};
        if (mode == QIcon::Selected) return {scheme.primary, Fill::Filled};
        if (!m_token.isEmpty()) return {scheme.token(m_token), Fill::Outlined};
        return {m_fixed.isValid() ? m_fixed : scheme.onSurfaceVariant, Fill::Outlined};
    }

    QString m_symbol, m_token;
    QColor m_fixed;
    QHash<QString, QPixmap> m_cache;
};

} // namespace

bool M3Icons::has(const QString& symbol) {
    const SymbolFont& font = SymbolFont::instance();
    return (font.isLoaded() && font.codepoint(symbol) != 0) || QFile::exists(svgPath(symbol));
}

bool M3Icons::symbolFontLoaded() { return SymbolFont::instance().isLoaded(); }

QString M3Icons::symbolFontFamily() { return SymbolFont::instance().family(); }

QIcon M3Icons::icon(const QString& symbol, const QColor& color) {
    if (!has(symbol)) return {};
    // A color of the scheme is remembered by its token, so the icon follows later theme changes
    const QString token = color.isValid() ? m3().tokenOf(color) : QStringLiteral("onSurfaceVariant");
    return QIcon(new SymbolIconEngine(symbol, token, token.isEmpty() ? color : QColor()));
}

void M3Icons::decorate(QAbstractButton* button, const QString& symbol, int size) {
    if (!button) return;
    button->setIcon(icon(symbol));
    button->setIconSize(QSize(size, size));
}

QLabel* M3Icons::label(const QString& symbol, QWidget* parent, int size, const QColor& color) {
    auto* l = new QLabel(parent);
    setLabelIcon(l, symbol, size, color);
    l->setFixedSize(size, size);
    return l;
}

void M3Icons::setLabelIcon(QLabel* label, const QString& symbol, int size, const QColor& color) {
    if (!label) return;
    const QIcon i = icon(symbol, color);
    // DarkTheme::applyScheme() re-renders labels that carry these properties
    label->setProperty("m3Icon", QVariant::fromValue(i));
    label->setProperty("m3IconSize", size);
    label->setPixmap(i.pixmap(size, size));
}

void M3Icons::addSearchIcon(QLineEdit* edit) {
    if (edit) edit->addAction(icon(QStringLiteral("search"), m3().onSurfaceMuted), QLineEdit::LeadingPosition);
}

} // namespace ea::gui
