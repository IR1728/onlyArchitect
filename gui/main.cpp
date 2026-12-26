#include <QApplication>
#include "MainWindow.hpp"
#include "DarkTheme.hpp"
#include "LanguageManager.hpp"
#include "ThemeManager.hpp"

#ifndef ONLYARCHITECT_VERSION
#define ONLYARCHITECT_VERSION "1.1.0"
#endif

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName("onlyArchitect Studio");
    app.setApplicationVersion(ONLYARCHITECT_VERSION);
    app.setOrganizationName("onlyArchitect");

    // Material Design 3: dark (Nord) or light (Gemini) as saved, applied before the window exists
    // so it never shows the other theme first; dynamic color from the saved seed
    auto& theme = ea::gui::ThemeManager::instance();
    theme.loadFromSettings();
    theme.apply();
    ea::gui::LanguageManager::instance().loadFromSettings();

    MainWindow window;
    if (argc > 1) {
        window.openFile(QString::fromLocal8Bit(argv[1]));
    }
    window.show();

    return app.exec();
}
