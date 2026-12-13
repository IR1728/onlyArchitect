#ifdef NDEBUG
#undef NDEBUG
#endif
// M3 / Nord / Gemini theme (diseño/ guide): dynamic color, "@token" stylesheets, Material Symbols
// variable font icons, UML glyphs and the exported SVG symbols.
#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QSettings>
#include <QStyleHints>
#include <QTreeWidget>
#include <cassert>
#include <filesystem>
#include <iostream>
#include <string>

#include "ea/diagram/SequenceModel.hpp"
#include "ea/diagram/SymbolGeometry.hpp"
#include "ea/diagram/DiagramRenderer.hpp"
#include "ea/repository/Repository.hpp"
#include "gui/DarkTheme.hpp"
#include "gui/M3Icons.hpp"
#include "gui/ThemeManager.hpp"
#include "gui/UmlIcons.hpp"

namespace {

using namespace ea::gui;

void testColorScheme() {
    DarkTheme::apply();
    assert(m3().primary == QColor("#88C0D0"));
    assert(m3().tertiary == QColor("#B48EAD"));
    assert(M3ColorScheme::fromSeed(DarkTheme::defaultSeed()).surfaceLow == M3ColorScheme().surfaceLow);

    const QColor seed("#A3BE8C");
    const M3ColorScheme green = M3ColorScheme::fromSeed(seed);
    assert(green.primary == seed);
    assert(green.surfaceLow != M3ColorScheme().surfaceLow); // tonal surfaces follow the seed
    std::cout << "  [ok] color scheme from seed\n";
}

void testThemedStyleSheets() {
    DarkTheme::apply();
    assert(themed("color: @primary;") == "color: #88c0d0;");
    assert(themed("border: 1px solid @unknownToken;") == "border: 1px solid @unknownToken;");

    QLabel label;
    setThemedStyleSheet(&label, "color: @primary;");
    DarkTheme::apply(QColor("#B48EAD"));
    assert(label.styleSheet() == "color: #b48ead;"); // re-skinned at runtime
    DarkTheme::apply();
    assert(label.styleSheet() == "color: #88c0d0;");
    std::cout << "  [ok] @token stylesheets follow the seed\n";
}

void testSymbolFont() {
    assert(M3Icons::symbolFontLoaded());
    assert(M3Icons::symbolFontFamily().contains("Material Symbols"));
    assert(M3Icons::has("search"));
    assert(M3Icons::has("workflow")); // only in the font, not among the bundled SVGs
    assert(!M3Icons::has("no_such_symbol"));

    const QIcon icon = M3Icons::icon("folder");
    assert(!icon.isNull());
    const QImage outlined = icon.pixmap(M3Icons::LargeSize, QIcon::Normal, QIcon::Off).toImage();
    const QImage filled = icon.pixmap(M3Icons::LargeSize, QIcon::Normal, QIcon::On).toImage();
    assert(!outlined.isNull() && !filled.isNull());
    assert(outlined != filled); // FILL axis + primary tint when checked
    std::cout << "  [ok] Material Symbols variable font\n";
}

void testUmlGlyphs() {
    for (int t = static_cast<int>(ea::ObjectType::Unknown); t <= static_cast<int>(ea::ObjectType::TimeLine); ++t) {
        const auto type = static_cast<ea::ObjectType>(t);
        assert(M3Icons::has(umlElementGlyph(type).symbol));
        assert(!umlElementIcon(type).isNull());
    }
    for (int t = static_cast<int>(ea::ConnectorType::Unknown); t <= static_cast<int>(ea::ConnectorType::CommunicationMessage); ++t) {
        assert(!umlRelationshipIcon(static_cast<ea::ConnectorType>(t)).isNull());
    }
    std::cout << "  [ok] UML element / relationship glyphs\n";
}

int addElement(ea::Repository& repo, int pkg, ea::ObjectType type, const std::string& name, const std::string& notes = "") {
    ea::Element e;
    e.SetType(type);
    e.SetName(name);
    e.SetNotes(notes);
    e.SetPackageID(pkg);
    return repo.AddElement(e)->GetElementID();
}

void place(ea::Repository& repo, ea::Diagram& diagram, int elementId, int left, int top, int width, int height) {
    auto o = std::make_shared<ea::DiagramObject>();
    o->SetElementID(elementId);
    o->SetLeft(left);
    o->SetTop(-top);
    o->SetRight(left + width);
    o->SetBottom(-(top + height));
    repo.AddElementToDiagram(diagram, o);
}

size_t count(const std::string& text, const std::string& needle) {
    size_t n = 0;
    for (size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + needle.size())) ++n;
    return n;
}

void testSvgSymbols() {
    const auto db = std::filesystem::temp_directory_path() / "onlyarchitect_test_theme.qea";
    std::filesystem::remove(db);
    ea::Repository repo;
    assert(repo.CreateRepository(db.string()));
    const int pkg = repo.GetModels().GetAt(0)->GetPackageID();

    const std::string longNote = "Los pedidos confirmados no se pueden editar. Cualquier cambio posterior requiere "
                                 "una nota de credito y un pedido nuevo, revisado por el area de facturacion.";
    const int note = addElement(repo, pkg, ea::ObjectType::Note, "nota", longNote);
    const int actor = addElement(repo, pkg, ea::ObjectType::Actor, "Vendedor");
    const int component = addElement(repo, pkg, ea::ObjectType::Component, "Facturacion");

    ea::Diagram d;
    d.SetName("Simbolos");
    d.SetType(ea::DiagramType::Logical);
    d.SetPackageID(pkg);
    repo.SaveDiagram(d);
    auto diagram = repo.GetDiagramByID(d.GetDiagramID());
    place(repo, *diagram, note, 40, 80, 220, 90);
    place(repo, *diagram, actor, 300, 80, 120, 120);
    place(repo, *diagram, component, 460, 80, 220, 90);

    const std::string svg = ea::DiagramRenderer().RenderToSVG(*diagram, repo);
    // note: wrapped on several lines that fit the 90 px symbol, cut with an ellipsis
    assert(svg.find("Los pedidos confirmados no") != std::string::npos);
    assert(svg.find(longNote) == std::string::npos);
    assert(svg.find("…") != std::string::npos);
    // actor: stick figure (head + 4 limbs) above its name; component: UML 2 glyph with two tabs
    assert(svg.find("<circle") != std::string::npos);
    assert(svg.find(">Vendedor</text>") != std::string::npos);
    assert(count(svg, "rx=\"1\" />") >= 2);
    // background covers the whole canvas (no "100%", which SVG Tiny viewers read as 100 units)
    assert(svg.find("width=\"100%\"") == std::string::npos);

    repo.CloseFile();
    std::filesystem::remove(db);
    std::cout << "  [ok] SVG note wrapping, actor and component symbols\n";
}

// Fork / Join: a thin bar (as PlantUML draws it), never a filled block, even in an old 170x100 box
void testSyncBars() {
    using ea::symbols::sync_bar;
    const auto wide = sync_bar({10, 20, 170, 100});
    assert(wide.width == 170 && wide.height == ea::symbols::SyncBarThickness && wide.y == 20 + (100 - wide.height) / 2);
    const auto tall = sync_bar({0, 0, 20, 140});
    assert(tall.height == 140 && tall.width == ea::symbols::SyncBarThickness && tall.x == 7);
    const auto size = ea::sequence::default_symbol_size(ea::ObjectType::ForkNode, ea::DiagramType::Activity);
    assert(size.width == ea::symbols::SyncBarDefaultLength && size.height == ea::symbols::SyncBarDefaultBox);
    assert(M3Icons::has(QStringLiteral("uml_fork")) && M3Icons::has(QStringLiteral("uml_join")));

    const auto db = std::filesystem::temp_directory_path() / "onlyarchitect_test_syncbar.qea";
    std::filesystem::remove(db);
    ea::Repository repo;
    assert(repo.CreateRepository(db.string()));
    const int pkg = repo.GetModels()[0]->GetPackageID();
    const int fork = addElement(repo, pkg, ea::ObjectType::ForkNode, "Repartir");
    ea::Diagram d;
    d.SetName("Actividad");
    d.SetType(ea::DiagramType::Activity);
    d.SetPackageID(pkg);
    repo.SaveDiagram(d);
    auto diagram = repo.GetDiagramByID(d.GetDiagramID());
    place(repo, *diagram, fork, 40, 80, 170, 100); // the block the old default size produced
    const std::string svg = ea::DiagramRenderer().RenderToSVG(*diagram, repo);
    assert(svg.find("width=\"170\" height=\"6\"") != std::string::npos && "a 6 px bar across the box");
    assert(svg.find("clipPath id=\"card-") == std::string::npos && "not drawn as a classifier card");
    repo.CloseFile();
    std::filesystem::remove(db);
    std::cout << "  [ok] Fork / Join synchronization bar (canvas geometry, default size, SVG, toolbox icon)\n";
}

void requireContrast(const char* what, const QColor& fg, const QColor& bg, double minimum) {
    const double ratio = contrastRatio(fg, bg);
    if (ratio < minimum) {
        std::cerr << "  contrast " << what << ": " << fg.name().toStdString() << " on " << bg.name().toStdString() << " = "
                  << ratio << " < " << minimum << "\n";
        assert(false);
    }
}

// WCAG 2.x (plan §6.1): body text AA 4.5, large text / UI parts 3.0
void checkSchemeContrast(const M3ColorScheme& s) {
    for (const QColor& bg : {s.surface, s.surfaceLow, s.surfaceContainer, s.surfaceHigh}) {
        requireContrast("onSurface", s.onSurface, bg, 7.0);
        requireContrast("onSurfaceVariant", s.onSurfaceVariant, bg, 4.5);
    }
    requireContrast("onSurfaceMuted", s.onSurfaceMuted, s.surfaceContainer, 4.5);
    requireContrast("primary", s.primary, s.canvasBackground, 4.5);
    requireContrast("onPrimary", s.onPrimary, s.primary, 4.5);
    requireContrast("onPrimaryContainer", s.onPrimaryContainer, s.primaryContainer, 4.5);
    requireContrast("onSecondaryContainer", s.onSecondaryContainer, s.secondaryContainer, 4.5);
    requireContrast("inverse (tooltip)", s.inverseOnSurface, s.inverseSurface, 4.5);
    requireContrast("connector", s.connectorLine, s.canvasBackground, 3.0);
    requireContrast("symbolBorder", s.symbolBorder, s.canvasBackground, 3.0);
    for (const QColor& code : {s.codeKeyword, s.codeString, s.codeNumber, s.codeType, s.codeVariable, s.codeComment}) {
        requireContrast("code token", code, s.codeBackground, 4.5);
    }
}

void testContrast() {
    checkSchemeContrast(M3ColorScheme::geminiLight());
    const M3ColorScheme light = M3ColorScheme::geminiLight();
    requireContrast("error", light.error, light.surface, 4.5);
    requireContrast("success", light.success, light.surface, 4.5);
    requireContrast("onErrorContainer", light.onErrorContainer, light.errorContainer, 4.5);
    requireContrast("onWarningContainer", light.onWarningContainer, light.warningContainer, 4.5);
    requireContrast("onSuccessContainer", light.onSuccessContainer, light.successContainer, 4.5);
    requireContrast("outline", light.outline, light.surface, 3.0);

    const M3ColorScheme dark = M3ColorScheme::currentDark();
    requireContrast("dark onSurface", dark.onSurface, dark.surface, 7.0);
    requireContrast("dark primary", dark.primary, dark.canvasBackground, 4.5);

    // A custom pale seed is darkened in light mode until it is readable on white
    for (const char* seed : {"#FFD54F", "#A3BE8C", "#88C0D0", "#FF80AB"}) {
        const M3ColorScheme s = M3ColorScheme::fromSeed(QColor(seed), true);
        assert(s.isLight);
        requireContrast("seeded primary", s.primary, QColor("#FFFFFF"), 4.5);
        requireContrast("seeded secondary", s.secondary, QColor("#FFFFFF"), 4.5);
        requireContrast("seeded onPrimaryContainer", s.onPrimaryContainer, s.primaryContainer, 4.5);
    }
    assert(readableOn(QColor("#FFFFFF")) == QColor("#1F1F1F"));
    assert(readableOn(QColor("#1E222A")) == QColor("#FFFFFF"));
    std::cout << "  [ok] WCAG contrast of the light and dark schemes\n";
}

QColor inkOf(const QIcon& icon) {
    const QImage img = icon.pixmap(M3Icons::LargeSize, QIcon::Normal, QIcon::Off).toImage().convertToFormat(QImage::Format_ARGB32);
    QColor best;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (!best.isValid() || c.alpha() > best.alpha()) best = c;
        }
    }
    return best;
}

int near(const QColor& a, const QColor& b) {
    return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
}

void testThemeSwitching() {
    auto& theme = ThemeManager::instance();
    theme.setMode(ThemeMode::Dark);
    assert(!m3().isLight && m3().primary == QColor("#88C0D0"));

    int changes = 0;
    const auto conn = QObject::connect(&theme, &ThemeManager::themeChanged, [&changes](const M3ColorScheme&) { ++changes; });

    QLabel label;
    setThemedStyleSheet(&label, "color: @primary; background: @primary/38;");
    assert(label.styleSheet() == "color: #88c0d0; background: rgba(136, 192, 208, 38);");

    QTreeWidget tree;
    auto* item = new QTreeWidgetItem(&tree, QStringList{"Clase"});
    item->setForeground(0, m3().onSurfaceMuted);

    const QIcon folder = M3Icons::icon("folder");
    assert(near(inkOf(folder), m3().onSurfaceVariant) < 24);

    // Dark -> Light: palette, QSS, cached item colors and live icons all follow
    theme.setMode(ThemeMode::Light);
    assert(changes == 1);
    assert(m3().isLight && m3().primary == QColor("#0B57D0"));
    assert(qApp->palette().color(QPalette::Window) == m3().surface);
    assert(label.styleSheet() == "color: #0b57d0; background: rgba(11, 87, 208, 38);");
    assert(item->foreground(0).color() == M3ColorScheme::geminiLight().onSurfaceMuted);
    assert(near(inkOf(folder), M3ColorScheme::geminiLight().onSurfaceVariant) < 24);
    assert(QSettings().value(ThemeManager::ModeSetting).toString() == "light");

    theme.setMode(ThemeMode::Light); // same scheme: no signal
    assert(changes == 1);

    // System: follows the platform preference (offscreen reports none -> dark)
    theme.setMode(ThemeMode::System);
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const bool systemLight = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
#else
    const bool systemLight = false;
#endif
    assert(m3().isLight == systemLight && theme.isLight() == systemLight);

    // Persisted mode is read back
    theme.setMode(ThemeMode::Light);
    theme.loadFromSettings();
    assert(theme.mode() == ThemeMode::Light);

    theme.toggle();
    assert(theme.mode() == ThemeMode::Dark && !m3().isLight);
    assert(label.styleSheet() == "color: #88c0d0; background: rgba(136, 192, 208, 38);");
    assert(item->foreground(0).color() == M3ColorScheme::currentDark().onSurfaceMuted);
    assert(ThemeManager::modeFromKey("LIGHT") == ThemeMode::Light && ThemeManager::modeFromKey("??") == ThemeMode::Dark);

    QObject::disconnect(conn);
    QSettings().remove(ThemeManager::ModeSetting);
    std::cout << "  [ok] hot swap dark -> light -> system -> dark, persistence, live icons and items\n";
}

void testLightExport() {
    const auto db = std::filesystem::temp_directory_path() / "onlyarchitect_test_theme_light.qea";
    std::filesystem::remove(db);
    ea::Repository repo;
    assert(repo.CreateRepository(db.string()));
    const int pkg = repo.GetModels().GetAt(0)->GetPackageID();
    const int cls = addElement(repo, pkg, ea::ObjectType::Class, "Pedido");
    ea::Diagram d;
    d.SetName("Claro");
    d.SetType(ea::DiagramType::Logical);
    d.SetPackageID(pkg);
    repo.SaveDiagram(d);
    auto diagram = repo.GetDiagramByID(d.GetDiagramID());
    place(repo, *diagram, cls, 40, 40, 160, 90);

    ea::DiagramRenderer renderer;
    const std::string dark = renderer.RenderToSVG(*diagram, repo);
    renderer.SetTheme(ea::DiagramRenderer::Theme::Light);
    const std::string light = renderer.RenderToSVG(*diagram, repo);
    assert(dark.find("#1E222A") != std::string::npos);
    assert(light.find("#1E222A") == std::string::npos);
    assert(light.find("#1F1F1F") != std::string::npos); // dark ink on white
    assert(light.find(">Pedido</text>") != std::string::npos);
    const std::string tikz = renderer.RenderToTikZ(*diagram, repo);
    assert(tikz.find("1E222A") == std::string::npos);

    repo.CloseFile();
    std::filesystem::remove(db);
    std::cout << "  [ok] light SVG / TikZ export\n";
}

} // namespace

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName("onlyArchitectTests"); // never touch the user's settings
    QCoreApplication::setApplicationName("test_theme");
    std::cout << "Running M3 theme tests\n";
    testColorScheme();
    testThemedStyleSheets();
    testSymbolFont();
    testUmlGlyphs();
    testSvgSymbols();
    testSyncBars();
    testContrast();
    testThemeSwitching();
    testLightExport();
    std::cout << "All M3 theme tests passed\n";
    return 0;
}
