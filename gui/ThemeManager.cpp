#include "ThemeManager.hpp"
#include "LanguageManager.hpp"

#include <QGuiApplication>
#include <QSettings>
#include <QStyleHints>

namespace ea::gui {

namespace {

bool sameScheme(const M3ColorScheme& a, const M3ColorScheme& b) {
    return a.isLight == b.isLight && a.primary == b.primary && a.secondary == b.secondary && a.tertiary == b.tertiary &&
           a.surface == b.surface && a.surfaceLow == b.surfaceLow && a.onSurface == b.onSurface;
}

} // namespace

ThemeManager& ThemeManager::instance() {
    static ThemeManager manager;
    return manager;
}

ThemeManager::ThemeManager() : QObject(nullptr) {}

QString ThemeManager::modeKey(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::Light: return QStringLiteral("light");
        case ThemeMode::System: return QStringLiteral("system");
        case ThemeMode::Dark: break;
    }
    return QStringLiteral("dark");
}

ThemeMode ThemeManager::modeFromKey(const QString& key) {
    const QString k = key.trimmed().toLower();
    if (k == QLatin1String("light")) return ThemeMode::Light;
    if (k == QLatin1String("system")) return ThemeMode::System;
    return ThemeMode::Dark;
}

QString ThemeManager::modeLabel(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::Light: return trq("status.theme_light", "Claro (Gemini)");
        case ThemeMode::System: return trq("status.theme_system", "Sistema");
        case ThemeMode::Dark: break;
    }
    return trq("status.theme_dark", "Oscuro (Nord)");
}

void ThemeManager::loadFromSettings() {
    QSettings settings;
    m_mode = modeFromKey(settings.value(ModeSetting, modeKey(ThemeMode::Dark)).toString());
    const QColor seed(settings.value(SeedSetting).toString());
    m_seed = seed.isValid() ? seed : QColor();
}

bool ThemeManager::systemPrefersLight() const {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Light;
#else
    return false;
#endif
}

bool ThemeManager::isLight() const {
    switch (m_mode) {
        case ThemeMode::Light: return true;
        case ThemeMode::Dark: return false;
        case ThemeMode::System: break;
    }
    return systemPrefersLight();
}

void ThemeManager::setMode(ThemeMode mode, bool persist) {
    m_mode = mode;
    if (persist) QSettings().setValue(ModeSetting, modeKey(mode));
    if (m_applied) apply();
}

void ThemeManager::setSeed(const QColor& seed, bool persist) {
    m_seed = seed.isValid() && seed.rgb() != DarkTheme::defaultSeed().rgb() && seed.rgb() != DarkTheme::defaultLightSeed().rgb()
                 ? seed
                 : QColor();
    if (persist) {
        if (m_seed.isValid()) QSettings().setValue(SeedSetting, m_seed.name());
        else QSettings().remove(SeedSetting);
    }
}

void ThemeManager::toggle() {
    setMode(isLight() ? ThemeMode::Dark : ThemeMode::Light);
}

void ThemeManager::watchSystemScheme() {
    if (m_watching) return;
    m_watching = true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
        if (m_mode == ThemeMode::System && m_applied) apply();
    });
#endif
}

void ThemeManager::apply() {
    static bool applying = false; // unsetting the app's color scheme notifies colorSchemeChanged
    if (applying) return;
    applying = true;
    watchSystemScheme();

    // The application color scheme also drives the native window frame (Windows 11 / macOS)
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    auto* hints = QGuiApplication::styleHints();
    if (m_mode == ThemeMode::System) hints->unsetColorScheme();
    else hints->setColorScheme(m_mode == ThemeMode::Light ? Qt::ColorScheme::Light : Qt::ColorScheme::Dark);
#endif

    const bool light = isLight();
    const M3ColorScheme next = M3ColorScheme::fromSeed(m_seed, light);
    const bool changed = !m_applied || !sameScheme(DarkTheme::scheme(), next);
    DarkTheme::applyScheme(next);
    m_applied = true;
    applying = false;
    if (changed) emit themeChanged(DarkTheme::scheme());
}

} // namespace ea::gui
