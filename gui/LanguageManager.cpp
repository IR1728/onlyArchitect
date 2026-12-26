#include "LanguageManager.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QSettings>
#include <QStandardPaths>

namespace ea::gui {

LanguageManager& LanguageManager::instance() {
    static LanguageManager mgr;
    return mgr;
}

QString LanguageManager::currentLanguage() const {
    const std::string& code = ea::i18n::language();
    return QString::fromUtf8(code.data(), static_cast<qsizetype>(code.size()));
}

void LanguageManager::loadFromSettings() {
    if (!m_overridesLoaded) {
        m_overridesLoaded = true;
        if (const QString env = qEnvironmentVariable("ONLYARCHITECT_I18N_DIR"); !env.isEmpty()) {
            ea::i18n::load_override_directory(env.toStdString());
        }
        if (QCoreApplication::instance()) {
            const QString app = QCoreApplication::applicationDirPath();
            ea::i18n::load_override_directory((app + QStringLiteral("/i18n")).toStdString());
            ea::i18n::load_override_directory((app + QStringLiteral("/../share/onlyarchitect/i18n")).toStdString());
            ea::i18n::load_override_directory((app + QStringLiteral("/../Resources/i18n")).toStdString());
            const QString cfg = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
            if (!cfg.isEmpty()) {
                ea::i18n::load_override_directory((cfg + QStringLiteral("/i18n")).toStdString());
            }
        }
    }

    QSettings settings;
    const QString saved = settings.value(QString::fromLatin1(LanguageSetting), QStringLiteral("es")).toString().trimmed();
    if (!saved.isEmpty()) {
        ea::i18n::set_language(saved.toStdString());
    }
}

bool LanguageManager::setLanguage(const QString& code, bool persist) {
    const QString clean = code.trimmed().toLower();
    if (clean.isEmpty()) return false;
    const bool changed = (currentLanguage() != clean);
    if (!ea::i18n::set_language(clean.toStdString())) return false;
    if (persist) {
        QSettings settings;
        settings.setValue(QString::fromLatin1(LanguageSetting), clean);
    }
    if (changed) emit languageChanged(clean);
    return true;
}

} // namespace ea::gui
