#pragma once

#include <QObject>
#include <QString>
#include <string_view>
#include "ea/core/I18n.hpp"

namespace ea::gui {

// Convenience helper for pulling localized UTF-8 strings directly as QString.
inline QString trq(std::string_view key, std::string_view fallback = {}) {
    const std::string& s = ea::i18n::tr(key, fallback);
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

inline QString trqf(std::string_view key, std::initializer_list<std::string_view> args,
                    std::string_view fallback = {}) {
    const std::string s = ea::i18n::fmt(key, args, fallback);
    return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size()));
}

class LanguageManager : public QObject {
    Q_OBJECT
public:
    static LanguageManager& instance();

    QString currentLanguage() const;
    void loadFromSettings();
    bool setLanguage(const QString& code, bool persist = true);

    static constexpr const char* LanguageSetting = "appearance/language";

signals:
    void languageChanged(const QString& code);

private:
    LanguageManager() = default;
    bool m_overridesLoaded{false};
};

} // namespace ea::gui
