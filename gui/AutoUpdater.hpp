#pragma once

#include <QByteArray>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;
class QWidget;

namespace ea::gui {

namespace updater {

enum class PlatformKind {
    WindowsInstaller,
    WindowsPortable,
    MacOsAppBundle,
    LinuxAppImage,
    LinuxDeb,
    Unknown
};

struct ReleaseInfo {
    QString tagName;       // e.g. "v1.0.7"
    QString version;       // e.g. "1.0.7"
    QString releaseNotes;  // markdown/text body from GitHub release
    QString htmlUrl;       // https://github.com/IR1728/onlyArchitect/releases/tag/v1.0.7
    QString assetName;     // matched platform installer filename
    QString assetUrl;      // HTTPS download URL for matched asset
    qint64 assetSize{0};
    QString checksumsUrl;  // HTTPS download URL for SHA256SUMS.txt (may be empty on older releases)
};

QString currentAppVersion();
QString normalizeVersion(const QString& versionOrTag);
bool isNewerVersion(const QString& candidateVersion, const QString& currentVersion);
bool isTrustedDownloadUrl(const QUrl& url);
QString expectedAssetName(PlatformKind platform);
PlatformKind detectPlatform(const QString& appExePath, const QString& appImageEnv,
                            bool windowsHasUninstaller, const QString& osKey);
PlatformKind detectRuntimePlatform();
std::optional<ReleaseInfo> parseGitHubReleaseJson(const QByteArray& json, PlatformKind platform);
QString parseSha256ForFile(const QByteArray& checksumsContent, const QString& filename);
bool verifyFileSha256(const QString& filePath, const QString& expectedHex);

} // namespace updater

// Non-blocking GitHub Releases auto-updater for Windows, macOS, and Linux.
// Verifies SHA-256 checksums before applying silent in-place upgrades on every OS.
class AutoUpdater : public QObject {
    Q_OBJECT
public:
    explicit AutoUpdater(QWidget* parentWindow, QObject* parent = nullptr);
    ~AutoUpdater() override = default;

    // Schedule a background check a few seconds after launch (skipped in headless/CI tests
    // and when the user disabled automatic checks).
    void scheduleStartupCheck();

    // Check GitHub Releases now. When silent=true, network errors, "up-to-date" notices,
    // and skipped versions are suppressed.
    void checkForUpdates(bool silent = false);

    static bool autoCheckEnabled();
    static void setAutoCheckEnabled(bool enabled);

private:
    void handleReleaseReply(QNetworkReply* reply, bool silent);
    void showUpdateDialog(const updater::ReleaseInfo& info);
    bool applyDownloadedUpdate(const QString& downloadedPath, const updater::ReleaseInfo& info,
                               QString& errorOut);

    QPointer<QWidget> m_parentWindow;
    QNetworkAccessManager* m_net{nullptr};
    bool m_checking{false};
};

} // namespace ea::gui
