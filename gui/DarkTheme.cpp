#include "DarkTheme.hpp"
#include "ThemeManager.hpp"

#include <QApplication>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QGraphicsView>
#include <QIcon>
#include <QLabel>
#include <QListWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QFontDatabase>
#include <QPalette>
#include <QRegularExpression>
#include <QStyleFactory>
#include <QWidget>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace ea::gui {

namespace {

// ---------------------------------------------------------------------------
// Typography helpers
// ---------------------------------------------------------------------------
QString firstInstalled(const QStringList& candidates, const QString& fallback) {
    const QStringList installed = QFontDatabase::families();
    for (const auto& family : candidates) {
        if (installed.contains(family, Qt::CaseInsensitive)) return family;
    }
    return fallback;
}

QFont makeFont(const QString& family, int pixelSize, QFont::Weight weight, qreal tracking = 0.0) {
    QFont font(family);
    font.setPixelSize(pixelSize);
    font.setWeight(weight);
    if (tracking != 0.0) font.setLetterSpacing(QFont::AbsoluteSpacing, tracking);
    return font;
}

// ---------------------------------------------------------------------------
// Color helpers (M3 tonal elevation: (1 - a) * surface + a * tint)
// ---------------------------------------------------------------------------
QColor blend(const QColor& base, const QColor& tint, float alpha) {
    auto mix = [alpha](int b, int t) { return static_cast<int>(std::lround(b * (1.0f - alpha) + t * alpha)); };
    return QColor(mix(base.red(), tint.red()), mix(base.green(), tint.green()), mix(base.blue(), tint.blue()));
}

float rotateHue(float hue, float turns) {
    float h = std::fmod(std::max(hue, 0.0f) + turns, 1.0f);
    return h < 0 ? h + 1.0f : h;
}

constexpr float ContainerTint = 0.28f; // primary container over the base surface
constexpr float AccentContainerTint = 0.25f;

// Dark containers and canvas colors that follow the accents (tonal elevation over Polar Night)
void deriveContainers(M3ColorScheme& s) {
    s.primaryContainer = blend(s.surface, s.primary, ContainerTint);
    s.secondaryContainer = blend(s.surface, s.secondary, ContainerTint);
    s.tertiaryContainer = blend(s.surface, s.tertiary, AccentContainerTint);
    s.errorContainer = blend(s.surface, s.error, AccentContainerTint);
    s.successContainer = blend(s.surface, s.success, AccentContainerTint);
    s.warningContainer = blend(s.surface, s.warning, AccentContainerTint);
    s.canvasBackground = s.surfaceLowest;
    s.canvasGridMinor = withAlpha(s.outline, 150);
    s.canvasGridMajor = s.outline;
    s.selectionHalo = withAlpha(s.primary, 46);
    s.connectorLine = s.secondary;
    s.connectorLabelBg = s.surfaceLow;
    s.symbolBorder = s.surfaceHighest;
    s.shadow = withAlpha(s.surfaceLowest, 110);
}

using ColorField = QColor M3ColorScheme::*;
// Content tokens first: tokenOf() maps a color back to the most meaningful name when two tokens
// share a value (in Nord, outline and surfaceHighest are both nord3)
constexpr std::pair<const char*, ColorField> TokenTable[] = {
    {"onSurface", &M3ColorScheme::onSurface},
    {"onSurfaceVariant", &M3ColorScheme::onSurfaceVariant},
    {"onSurfaceMuted", &M3ColorScheme::onSurfaceMuted},
    {"onSurfaceDisabled", &M3ColorScheme::onSurfaceDisabled},
    {"primary", &M3ColorScheme::primary},
    {"primaryStrong", &M3ColorScheme::primaryStrong},
    {"secondary", &M3ColorScheme::secondary},
    {"tertiary", &M3ColorScheme::tertiary},
    {"error", &M3ColorScheme::error},
    {"warning", &M3ColorScheme::warning},
    {"success", &M3ColorScheme::success},
    {"onPrimary", &M3ColorScheme::onPrimary},
    {"onPrimaryContainer", &M3ColorScheme::onPrimaryContainer},
    {"onSecondaryContainer", &M3ColorScheme::onSecondaryContainer},
    {"onError", &M3ColorScheme::onError},
    {"onErrorContainer", &M3ColorScheme::onErrorContainer},
    {"onWarningContainer", &M3ColorScheme::onWarningContainer},
    {"onSuccessContainer", &M3ColorScheme::onSuccessContainer},
    {"inverseOnSurface", &M3ColorScheme::inverseOnSurface},
    {"outline", &M3ColorScheme::outline},
    {"outlineVariant", &M3ColorScheme::outlineVariant},
    {"connectorLine", &M3ColorScheme::connectorLine},
    {"symbolBorder", &M3ColorScheme::symbolBorder},
    {"canvasBackground", &M3ColorScheme::canvasBackground},
    {"surfaceLowest", &M3ColorScheme::surfaceLowest},
    {"surface", &M3ColorScheme::surface},
    {"surfaceLow", &M3ColorScheme::surfaceLow},
    {"surfaceContainer", &M3ColorScheme::surfaceContainer},
    {"surfaceHigh", &M3ColorScheme::surfaceHigh},
    {"surfaceHighest", &M3ColorScheme::surfaceHighest},
    {"primaryContainer", &M3ColorScheme::primaryContainer},
    {"secondaryContainer", &M3ColorScheme::secondaryContainer},
    {"tertiaryContainer", &M3ColorScheme::tertiaryContainer},
    {"errorContainer", &M3ColorScheme::errorContainer},
    {"warningContainer", &M3ColorScheme::warningContainer},
    {"successContainer", &M3ColorScheme::successContainer},
    {"inverseSurface", &M3ColorScheme::inverseSurface},
    {"canvasGridMinor", &M3ColorScheme::canvasGridMinor},
    {"canvasGridMajor", &M3ColorScheme::canvasGridMajor},
    {"selectionHalo", &M3ColorScheme::selectionHalo},
    {"connectorLabelBg", &M3ColorScheme::connectorLabelBg},
    {"shadow", &M3ColorScheme::shadow},
    {"codeBackground", &M3ColorScheme::codeBackground},
    {"codeKeyword", &M3ColorScheme::codeKeyword},
    {"codeString", &M3ColorScheme::codeString},
    {"codeNumber", &M3ColorScheme::codeNumber},
    {"codeType", &M3ColorScheme::codeType},
    {"codeVariable", &M3ColorScheme::codeVariable},
    {"codeComment", &M3ColorScheme::codeComment},
    // aliases used by the guide's token names
    {"surfaceContainerLowest", &M3ColorScheme::surfaceLowest},
    {"surfaceContainerLow", &M3ColorScheme::surfaceLow},
    {"surfaceContainerHigh", &M3ColorScheme::surfaceHigh},
    {"surfaceContainerHighest", &M3ColorScheme::surfaceHighest},
};

constexpr const char* QssTemplateProperty = "m3QssTemplate";

M3ColorScheme& currentScheme() {
    static M3ColorScheme scheme;
    return scheme;
}

void applyPalette(const M3ColorScheme& c) {
    QPalette p;
    p.setColor(QPalette::Window, c.surface);
    p.setColor(QPalette::WindowText, c.onSurface);
    p.setColor(QPalette::Base, c.surfaceLow);
    p.setColor(QPalette::AlternateBase, c.surfaceContainer);
    p.setColor(QPalette::ToolTipBase, c.surfaceHigh);
    p.setColor(QPalette::ToolTipText, c.onSurface);
    p.setColor(QPalette::PlaceholderText, c.onSurfaceDisabled);
    p.setColor(QPalette::Text, c.onSurface);
    p.setColor(QPalette::Button, c.surfaceContainer);
    p.setColor(QPalette::ButtonText, c.onSurface);
    p.setColor(QPalette::BrightText, c.primary);
    p.setColor(QPalette::Link, c.primary);
    p.setColor(QPalette::Highlight, c.primaryContainer);
    p.setColor(QPalette::HighlightedText, c.onPrimaryContainer);
    p.setColor(QPalette::ToolTipBase, c.inverseSurface);
    p.setColor(QPalette::ToolTipText, c.inverseOnSurface);
    p.setColor(QPalette::Light, c.surfaceHighest);
    p.setColor(QPalette::Midlight, c.surfaceHigh);
    p.setColor(QPalette::Mid, c.outlineVariant);
    p.setColor(QPalette::Dark, c.outline);
    p.setColor(QPalette::Shadow, c.isLight ? QColor(0, 0, 0, 60) : c.surfaceLowest);
    p.setColor(QPalette::LinkVisited, c.tertiary);
    p.setColor(QPalette::Disabled, QPalette::Text, c.onSurfaceDisabled);
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c.onSurfaceDisabled);
    p.setColor(QPalette::Disabled, QPalette::WindowText, c.onSurfaceDisabled);
    p.setColor(QPalette::Disabled, QPalette::Highlight, c.surfaceHighest);
    p.setColor(QPalette::Disabled, QPalette::HighlightedText, c.onSurfaceDisabled);
    p.setColor(QPalette::Disabled, QPalette::PlaceholderText, c.onSurfaceDisabled);
    qApp->setPalette(p);
}

void reapplyWidgetStyles() {
    for (QWidget* widget : QApplication::allWidgets()) {
        const QVariant tpl = widget->property(QssTemplateProperty);
        if (tpl.isValid()) widget->setStyleSheet(themed(tpl.toString()));
        widget->update();
    }
}

// The same token in the new scheme (alpha kept); colors that are no token stay as they are
QColor remapColor(const QColor& color, const M3ColorScheme& from, const M3ColorScheme& to) {
    const QString name = from.tokenOf(color);
    if (name.isEmpty()) return color;
    return withAlpha(to.token(name), color.alpha());
}

QBrush remapBrush(const QBrush& brush, const M3ColorScheme& from, const M3ColorScheme& to) {
    if (brush.style() != Qt::SolidPattern) return brush;
    QBrush out(brush);
    out.setColor(remapColor(brush.color(), from, to));
    return out;
}

// Colors that views keep instead of reading the scheme when they paint
void retintViews(const M3ColorScheme& from, const M3ColorScheme& to) {
    for (QWidget* widget : QApplication::allWidgets()) {
        if (auto* tree = qobject_cast<QTreeWidget*>(widget)) {
            std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
                for (int c = 0; c < tree->columnCount(); ++c) {
                    item->setForeground(c, remapBrush(item->foreground(c), from, to));
                    item->setBackground(c, remapBrush(item->background(c), from, to));
                }
                for (int i = 0; i < item->childCount(); ++i) walk(item->child(i));
            };
            for (int i = 0; i < tree->topLevelItemCount(); ++i) walk(tree->topLevelItem(i));
        } else if (auto* list = qobject_cast<QListWidget*>(widget)) {
            for (int i = 0; i < list->count(); ++i) {
                auto* item = list->item(i);
                item->setForeground(remapBrush(item->foreground(), from, to));
                item->setBackground(remapBrush(item->background(), from, to));
            }
        } else if (auto* table = qobject_cast<QTableWidget*>(widget)) {
            for (int r = 0; r < table->rowCount(); ++r) {
                for (int c = 0; c < table->columnCount(); ++c) {
                    if (auto* item = table->item(r, c)) {
                        item->setForeground(remapBrush(item->foreground(), from, to));
                        item->setBackground(remapBrush(item->background(), from, to));
                    }
                }
            }
        } else if (auto* label = qobject_cast<QLabel*>(widget); label && label->property("m3Icon").isValid()) {
            const int size = label->property("m3IconSize").toInt();
            label->setPixmap(label->property("m3Icon").value<QIcon>().pixmap(size, size)); // the engine repaints in the new scheme
        } else if (auto* view = qobject_cast<QGraphicsView*>(widget)) {
            view->setBackgroundBrush(remapBrush(view->backgroundBrush(), from, to));
            if (auto* scene = view->scene()) {
                scene->setBackgroundBrush(remapBrush(scene->backgroundBrush(), from, to));
                for (auto* item : scene->items()) {
                    if (auto* text = dynamic_cast<QGraphicsTextItem*>(item)) {
                        text->setDefaultTextColor(remapColor(text->defaultTextColor(), from, to));
                    }
                }
                scene->update();
            }
            view->resetCachedContent();
            view->viewport()->update();
        }
    }
}

// Global QSS: Gemini-style pills, M3 tonal surfaces, 4 px grid paddings
const char* const GlobalQss = R"(
    /* ===== Base ===== */
    QMainWindow, QDialog, QWidget#CentralHost { background-color: @surface; color: @onSurface; }
    QWidget { color: @onSurface; selection-background-color: @primaryContainer; selection-color: @onPrimaryContainer; }
    QToolTip { background-color: @inverseSurface; color: @inverseOnSurface; border: none; border-radius: 8px; padding: 4px 8px; }

    /* ===== Workspace mode selector (pills) ===== */
    QTabBar#WorkspaceTabBar { background-color: @surfaceLowest; qproperty-drawBase: 0; }
    QTabBar#WorkspaceTabBar::tab {
        background-color: transparent; color: @onSurfaceMuted; font-weight: 600;
        padding: 8px 20px; margin: 4px 4px 4px 0px; border-radius: 16px; border: 1px solid transparent;
    }
    QTabBar#WorkspaceTabBar::tab:hover { background-color: @surfaceContainer; color: @onSurface; }
    QTabBar#WorkspaceTabBar::tab:selected { background-color: @primaryContainer; color: @onPrimaryContainer; border: 1px solid @primary; }

    /* ===== Standard tabs ===== */
    QTabWidget::pane { border: 1px solid @outlineVariant; background-color: @surfaceLow; border-radius: 12px; top: -1px; }
    QTabBar::tab {
        background-color: transparent; color: @onSurfaceMuted; padding: 8px 16px; margin-right: 4px;
        border-top-left-radius: 12px; border-top-right-radius: 12px; border: none; border-bottom: 2px solid transparent;
    }
    QTabBar::tab:hover { background-color: @surfaceHigh; color: @onSurface; }
    QTabBar::tab:selected { color: @primary; font-weight: 600; border-bottom: 2px solid @primary; background-color: @surfaceLow; }

    /* ===== Menu bar and menus ===== */
    QMenuBar { background-color: @surface; border-bottom: 1px solid @outlineVariant; padding: 4px 8px; font-weight: 500; }
    QMenuBar::item { background: transparent; padding: 4px 12px; border-radius: 12px; }
    QMenuBar::item:selected { background-color: @surfaceHigh; color: @primary; }
    QMenu { background-color: @surfaceContainer; border: 1px solid @outline; border-radius: 12px; padding: 4px; }
    QMenu::item { padding: 8px 24px 8px 12px; border-radius: 8px; margin: 2px 4px; }
    QMenu::item:selected { background-color: @primaryContainer; color: @onPrimaryContainer; }
    QMenu::item:disabled { color: @onSurfaceDisabled; }
    QMenu::separator { height: 1px; background-color: @outlineVariant; margin: 4px 12px; }

    /* ===== Toolbars ===== */
    QToolBar { background-color: @surface; border-bottom: 1px solid @outlineVariant; spacing: 4px; padding: 4px 8px; }
    QToolBar::separator { width: 1px; background-color: @outlineVariant; margin: 4px 8px; }
    QToolButton { background-color: transparent; color: @onSurfaceVariant; border: 1px solid transparent; border-radius: 16px; padding: 4px 12px; }
    QToolButton:hover { background-color: @surfaceHigh; color: @onSurface; }
    QToolButton:pressed { background-color: @surfaceHighest; color: @onSurface; }
    QToolButton:checked { background-color: @secondaryContainer; color: @onSecondaryContainer; }

    /* ===== Dock widgets ===== */
    QDockWidget { color: @onSurface; font-weight: 600; titlebar-close-icon: url(); titlebar-normal-icon: url(); }
    QDockWidget::title {
        background-color: @surfaceLow; padding: 8px 16px; border-bottom: 1px solid @outlineVariant;
        border-top-left-radius: 12px; border-top-right-radius: 12px;
    }

    /* ===== Trees and lists (M3 indentation and pill selection) ===== */
    QTreeView, QListView, QTableView {
        background-color: @surfaceLow; color: @onSurface; border: 1px solid @outlineVariant; border-radius: 12px;
        gridline-color: @outlineVariant; outline: none; padding: 4px;
    }
    QTreeView::item, QListView::item { padding: 4px 8px; margin: 2px 0px; border-radius: 8px; }
    QTreeView::item:hover, QListView::item:hover { background-color: @surfaceHigh; }
    QTreeView::item:selected, QListView::item:selected { background-color: @primaryContainer; color: @onPrimaryContainer; }
    QHeaderView::section {
        background-color: @surfaceHigh; color: @onSurfaceMuted; padding: 4px 8px; border: none;
        border-right: 1px solid @outlineVariant; border-bottom: 1px solid @outlineVariant; font-weight: 600;
    }

    /* ===== Inputs (12 px horizontal / 8 px vertical padding) ===== */
    QLineEdit, QTextEdit, QPlainTextEdit, QComboBox, QSpinBox, QDoubleSpinBox {
        background-color: @surfaceContainer; color: @onSurface; border: 1px solid @outline; border-radius: 8px;
        padding: 4px 12px; selection-background-color: @primaryContainer;
    }
    QLineEdit:focus, QTextEdit:focus, QPlainTextEdit:focus, QComboBox:focus, QSpinBox:focus {
        border: 2px solid @primary; background-color: @surfaceHigh;
    }
    QLineEdit:disabled, QComboBox:disabled { color: @onSurfaceDisabled; }
    QComboBox::drop-down { border: none; width: 24px; }
    QComboBox QAbstractItemView { background-color: @surfaceContainer; border: 1px solid @outline; border-radius: 8px; selection-background-color: @primaryContainer; }

    /* ===== Gemini pill buttons ===== */
    QPushButton {
        background-color: @surfaceContainer; color: @onSurface; border: 1px solid @outline; border-radius: 16px;
        padding: 8px 20px; font-weight: 600;
    }
    QPushButton:hover { background-color: @surfaceHigh; border-color: @primary; }
    QPushButton:pressed { background-color: @surfaceHighest; }
    QPushButton:disabled { color: @onSurfaceDisabled; border-color: @outlineVariant; }
    QPushButton[primary="true"], QPushButton#PrimaryBtn {
        background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 @primary, stop:0.5 @secondary, stop:1 @tertiary);
        color: @onPrimary; border: none;
    }
    QPushButton[primary="true"]:hover, QPushButton#PrimaryBtn:hover { border: 1px solid @onSurface; }

    QCheckBox, QRadioButton { spacing: 8px; }
    QGroupBox { border: 1px solid @outlineVariant; border-radius: 12px; margin-top: 16px; padding: 12px; }
    QGroupBox::title { subcontrol-origin: margin; left: 12px; padding: 0px 4px; color: @onSurfaceMuted; }

    /* ===== Status bar ===== */
    QStatusBar { background-color: @surface; color: @onSurfaceMuted; border-top: 1px solid @outlineVariant; }

    /* ===== Minimal scrollbars ===== */
    QScrollBar:vertical { background: transparent; width: 8px; margin: 4px 2px; }
    QScrollBar::handle:vertical { background: @outline; border-radius: 4px; min-height: 24px; }
    QScrollBar:horizontal { background: transparent; height: 8px; margin: 2px 4px; }
    QScrollBar::handle:horizontal { background: @outline; border-radius: 4px; min-width: 24px; }
    QScrollBar::handle:hover { background: @primary; }
    QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
    QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }

    /* ===== Progress and sliders ===== */
    QProgressBar { background-color: @surfaceContainer; border: none; border-radius: 8px; text-align: center; color: @onSurface; }
    QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 @primary, stop:1 @tertiary); border-radius: 8px; }
    QSlider::groove:horizontal { height: 4px; background: @outline; border-radius: 2px; }
    QSlider::sub-page:horizontal { background: @primary; border-radius: 2px; }
    QSlider::handle:horizontal { background: @primary; width: 16px; margin: -6px 0; border-radius: 8px; }
)";

} // namespace

// ============================================================================
// M3Typography
// ============================================================================
QString M3Typography::sansFamily() {
    static const QString family = firstInstalled(
        {"Inter", "Plus Jakarta Sans", "Google Sans", "Segoe UI Variable Display", "Segoe UI", "Noto Sans", "Cantarell"},
        QFontDatabase::systemFont(QFontDatabase::GeneralFont).family());
    return family;
}

QString M3Typography::monoFamily() {
    static const QString family = firstInstalled(
        {"JetBrains Mono", "Fira Code", "Cascadia Code", "Fira Mono", "Noto Sans Mono", "DejaVu Sans Mono", "Consolas"},
        QFontDatabase::systemFont(QFontDatabase::FixedFont).family());
    return family;
}

QFont M3Typography::headlineMedium() { return makeFont(sansFamily(), 24, QFont::DemiBold, -0.2); }
QFont M3Typography::titleLarge() { return makeFont(sansFamily(), 18, QFont::DemiBold); }
QFont M3Typography::titleMedium() { return makeFont(sansFamily(), 14, QFont::DemiBold, 0.15); }
QFont M3Typography::titleSmall() { return makeFont(sansFamily(), 13, QFont::Medium, 0.1); }
QFont M3Typography::bodyMedium() { return makeFont(sansFamily(), 13, QFont::Normal, 0.25); }
QFont M3Typography::bodySmallMono() { return makeFont(monoFamily(), 12, QFont::Normal); }
QFont M3Typography::labelLarge() { return makeFont(sansFamily(), 13, QFont::Medium, 0.1); }
QFont M3Typography::labelMedium() { return makeFont(sansFamily(), 11, QFont::Medium, 0.5); }
QFont M3Typography::labelSmall() { return makeFont(sansFamily(), 10, QFont::DemiBold, 0.6); }

// ============================================================================
// M3ColorScheme
// ============================================================================
M3ColorScheme::M3ColorScheme() { deriveContainers(*this); }

M3ColorScheme M3ColorScheme::currentDark() { return M3ColorScheme(); }

M3ColorScheme M3ColorScheme::geminiLight() {
    M3ColorScheme s;
    s.isLight = true;
    // Tonal surfaces: cool blue-grey elevation instead of hard borders
    s.surfaceLowest = QColor("#FFFFFF");
    s.surface = QColor("#F8FAFD");
    s.surfaceLow = QColor("#F0F4F9");
    s.surfaceContainer = QColor("#FFFFFF");
    s.surfaceHigh = QColor("#E9EEF6");
    s.surfaceHighest = QColor("#DDE3EA");
    // Gemini accents
    s.primary = QColor("#0B57D0");
    s.primaryStrong = QColor("#0842A0");
    s.onPrimary = QColor("#FFFFFF");
    s.primaryContainer = QColor("#D3E3FD");
    s.onPrimaryContainer = QColor("#041E49");
    s.secondary = QColor("#00639B");
    s.secondaryContainer = QColor("#C2E7FF");
    s.onSecondaryContainer = QColor("#001D35");
    s.tertiary = QColor("#7438C9"); // stereotypes, interfaces, AI accent (success is the green)
    s.tertiaryContainer = QColor("#EADDFF");
    // Content and outlines
    s.onSurface = QColor("#1F1F1F");
    s.onSurfaceVariant = QColor("#444746");
    s.onSurfaceMuted = QColor("#5F6368");
    s.onSurfaceDisabled = QColor("#8E918F");
    s.outline = QColor("#747775");
    s.outlineVariant = QColor("#C4C7C5");
    // Semantics
    s.error = QColor("#B3261E");
    s.onError = QColor("#FFFFFF");
    s.errorContainer = QColor("#F9DEDC");
    s.onErrorContainer = QColor("#410E0B");
    s.warning = QColor("#B06000");
    s.warningContainer = QColor("#FEF3C7");
    s.onWarningContainer = QColor("#3B2400");
    s.success = QColor("#146C2E");
    s.successContainer = QColor("#C4EED0");
    s.onSuccessContainer = QColor("#072711");
    s.inverseSurface = QColor("#303030");
    s.inverseOnSurface = QColor("#F2F2F2");
    // Canvas
    s.canvasBackground = QColor("#FFFFFF");
    s.canvasGridMinor = QColor("#EDF1F7");
    s.canvasGridMajor = QColor("#DCE2EC");
    s.selectionHalo = QColor(11, 87, 208, 36);
    s.connectorLine = QColor("#444746");
    s.connectorLabelBg = QColor(255, 255, 255, 230);
    s.symbolBorder = QColor("#747775");
    s.shadow = QColor(31, 31, 31, 28);
    // Code
    s.codeBackground = QColor("#F8FAFD");
    s.codeKeyword = QColor("#8430CE");
    s.codeString = QColor("#188038");
    s.codeNumber = QColor("#B55908");
    s.codeType = QColor("#996900");
    s.codeVariable = QColor("#D93025");
    s.codeComment = QColor("#5F6368");
    return s;
}

namespace {

// Darkest/lightest variant of `color` (same hue) that reaches `ratio` against `background`
QColor withContrast(QColor color, const QColor& background, double ratio, bool darken) {
    for (int i = 0; i < 40 && contrastRatio(color, background) < ratio; ++i) color = darken ? color.darker(108) : color.lighter(108);
    return color;
}

QColor hsl(float hue, float saturation, float lightness) {
    return QColor::fromHslF(hue, std::clamp(saturation, 0.0f, 1.0f), std::clamp(lightness, 0.0f, 1.0f));
}

M3ColorScheme lightFromSeed(const QColor& seed) {
    M3ColorScheme s = M3ColorScheme::geminiLight();
    if (!seed.isValid() || seed.rgb() == DarkTheme::defaultLightSeed().rgb() || seed.rgb() == DarkTheme::defaultSeed().rgb()) return s;
    const float hue = std::max(0.0f, seed.hslHueF()), sat = seed.hslSaturationF();
    s.primary = withContrast(seed, QColor("#FFFFFF"), 4.5, true);
    s.primaryStrong = s.primary.darker(125);
    s.primaryContainer = hsl(hue, sat * 0.9f, 0.90f);
    s.onPrimaryContainer = hsl(hue, 0.8f, 0.13f);
    s.secondary = withContrast(hsl(rotateHue(hue, 0.06f), sat * 0.8f, 0.35f), QColor("#FFFFFF"), 4.5, true);
    s.secondaryContainer = hsl(rotateHue(hue, 0.06f), sat * 0.8f, 0.88f);
    s.onSecondaryContainer = hsl(rotateHue(hue, 0.06f), 0.8f, 0.12f);
    s.tertiary = withContrast(hsl(rotateHue(hue, 0.22f), 0.55f, 0.42f), QColor("#FFFFFF"), 4.5, true);
    s.tertiaryContainer = hsl(rotateHue(hue, 0.22f), 0.55f, 0.92f);
    s.surface = blend(QColor("#F8FAFD"), seed, 0.02f);
    s.surfaceLow = blend(QColor("#F0F4F9"), seed, 0.03f);
    s.surfaceHigh = blend(QColor("#E9EEF6"), seed, 0.04f);
    s.surfaceHighest = blend(QColor("#DDE3EA"), seed, 0.05f);
    s.selectionHalo = withAlpha(s.primary, 36);
    return s;
}

} // namespace

M3ColorScheme M3ColorScheme::fromSeed(const QColor& seed, bool light) {
    if (light) return lightFromSeed(seed);
    M3ColorScheme s;
    if (!seed.isValid() || seed.rgb() == DarkTheme::defaultSeed().rgb() || seed.rgb() == DarkTheme::defaultLightSeed().rgb()) return s;

    constexpr float SecondaryHueShift = 0.06f; // harmonious neighbours of the seed (Gemini gradient)
    constexpr float TertiaryHueShift = 0.22f;
    const QColor nord0("#2E3440"), nord1("#3B4252"), nord2("#434C5E"), nord3("#4C566A");

    s.primary = seed;
    s.surfaceLow = blend(nord0, seed, 0.05f);
    s.surfaceContainer = blend(nord1, seed, 0.07f);
    s.surfaceHigh = blend(nord2, seed, 0.09f);
    s.surfaceHighest = blend(nord3, seed, 0.12f);
    s.primaryStrong = seed.darker(140);
    s.secondary = QColor::fromHslF(rotateHue(seed.hslHueF(), SecondaryHueShift),
                                   std::min(1.0f, seed.hslSaturationF() * 0.85f), 0.65f);
    s.tertiary = QColor::fromHslF(rotateHue(seed.hslHueF(), TertiaryHueShift), 0.45f, 0.68f);
    deriveContainers(s);
    return s;
}

QColor M3ColorScheme::token(const QString& name) const {
    for (const auto& [key, field] : TokenTable) {
        if (name == QLatin1String(key)) return this->*field;
    }
    return {};
}

QString M3ColorScheme::tokenOf(const QColor& color) const {
    if (!color.isValid()) return {};
    for (const auto& [key, field] : TokenTable) {
        const QColor& c = this->*field;
        if (c.rgb() == color.rgb() && (c.alpha() == 255 || c.alpha() == color.alpha())) return QString::fromLatin1(key);
    }
    return {};
}

double relativeLuminance(const QColor& color) {
    auto lin = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
    return 0.2126 * lin(color.redF()) + 0.7152 * lin(color.greenF()) + 0.0722 * lin(color.blueF());
}

double contrastRatio(const QColor& a, const QColor& b) {
    const double la = relativeLuminance(a), lb = relativeLuminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

QColor ensureContrast(const QColor& color, const QColor& background, double ratio) {
    const bool darken = relativeLuminance(background) > 0.18;
    QColor c = color;
    for (int i = 0; i < 40 && contrastRatio(c, background) < ratio; ++i) c = darken ? c.darker(110) : c.lighter(110);
    return c;
}

QColor readableOn(const QColor& fill) {
    const QColor dark("#1F1F1F"), light("#FFFFFF");
    return contrastRatio(dark, fill) >= contrastRatio(light, fill) ? dark : light;
}

// ============================================================================
// DarkTheme
// ============================================================================
QColor DarkTheme::defaultSeed() { return QColor(0x88, 0xC0, 0xD0); }

QColor DarkTheme::defaultLightSeed() { return QColor(0x0B, 0x57, 0xD0); }

const M3ColorScheme& DarkTheme::scheme() { return currentScheme(); }

GeminiGradient DarkTheme::geminiGradient() {
    const auto& c = scheme();
    return {c.primary, c.secondary, c.tertiary};
}

QString DarkTheme::styleSheet() { return themed(QString::fromUtf8(GlobalQss)); }

void DarkTheme::apply(const QColor& seed) {
    ThemeManager::instance().setSeed(seed, false);
    ThemeManager::instance().apply();
}

void DarkTheme::applyScheme(const M3ColorScheme& scheme) {
    const M3ColorScheme previous = currentScheme();
    currentScheme() = scheme;
    if (!qApp->style() || qApp->style()->name().compare(QLatin1String("fusion"), Qt::CaseInsensitive) != 0) {
        qApp->setStyle(QStyleFactory::create("Fusion"));
    }
    qApp->setFont(M3Typography::bodyMedium());
    applyPalette(currentScheme());
    qApp->setStyleSheet(styleSheet());
    reapplyWidgetStyles();
    retintViews(previous, currentScheme());
}

QString themed(const QString& qssTemplate) {
    static const QRegularExpression placeholder(QStringLiteral("@([A-Za-z]+)(?:/([0-9]{1,3}))?"));
    const auto& scheme = DarkTheme::scheme();
    QString result;
    result.reserve(qssTemplate.size());
    qsizetype last = 0;
    for (auto it = placeholder.globalMatch(qssTemplate); it.hasNext();) {
        const auto match = it.next();
        const QColor color = scheme.token(match.captured(1));
        result += QStringView(qssTemplate).mid(last, match.capturedStart() - last);
        if (!color.isValid()) {
            result += match.captured(0);
        } else if (match.hasCaptured(2) && !match.captured(2).isEmpty()) {
            result += QStringLiteral("rgba(%1, %2, %3, %4)").arg(color.red()).arg(color.green()).arg(color.blue())
                          .arg(std::clamp(match.captured(2).toInt(), 0, 255));
        } else {
            result += color.name();
        }
        last = match.capturedEnd();
    }
    result += QStringView(qssTemplate).mid(last);
    return result;
}

void setThemedStyleSheet(QWidget* widget, const QString& qssTemplate) {
    if (!widget) return;
    widget->setProperty(QssTemplateProperty, qssTemplate);
    widget->setStyleSheet(themed(qssTemplate));
}

} // namespace ea::gui
