#pragma once

// Light / dark / system theme selection (plan_de_implementación_modo_claro §4).
// DarkTheme keeps the color schemes, the global QSS and the "@token" machinery; ThemeManager
// decides which scheme is active: the mode (persisted under "appearance/themeMode"), the accent
// seed (persisted under "theme/seed"), and in System mode the operating system's preference,
// followed live. themeChanged() is emitted only when the effective scheme changes.

#include <QColor>
#include <QObject>
#include <QString>

#include "DarkTheme.hpp"

namespace ea::gui {

enum class ThemeMode { Dark, Light, System };

class ThemeManager : public QObject {
    Q_OBJECT
public:
    static ThemeManager& instance();

    ThemeMode mode() const { return m_mode; }
    QColor seed() const { return m_seed; }
    bool isLight() const; // effective: System resolves to the OS preference
    const M3ColorScheme& scheme() const { return DarkTheme::scheme(); }

    // Reads mode and seed from QSettings (does not apply them)
    void loadFromSettings();

    void setMode(ThemeMode mode, bool persist = true); // applies when a scheme is already active
    void setSeed(const QColor& seed, bool persist = true);
    void toggle(); // light <-> dark (from System: the opposite of what it shows now)

    // Applies the effective scheme to the application (palette, QSS, widgets, native title bar)
    void apply();

    static QString modeKey(ThemeMode mode);           // "dark", "light", "system"
    static ThemeMode modeFromKey(const QString& key);   // dark for anything unknown
    static QString modeLabel(ThemeMode mode);          // for menus

    static constexpr const char* ModeSetting = "appearance/themeMode";
    static constexpr const char* SeedSetting = "theme/seed";

signals:
    void themeChanged(const ea::gui::M3ColorScheme& scheme);

private:
    ThemeManager();
    bool systemPrefersLight() const;
    void watchSystemScheme();

    ThemeMode m_mode{ThemeMode::Dark};
    QColor m_seed;
    bool m_applied{false};
    bool m_watching{false};
};

} // namespace ea::gui
