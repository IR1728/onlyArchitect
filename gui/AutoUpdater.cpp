#include "AutoUpdater.hpp"
#include "DarkTheme.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QVersionNumber>

#ifndef ONLYARCHITECT_VERSION
#define ONLYARCHITECT_VERSION "1.0.7"
#endif

namespace ea::gui {

namespace {

constexpr const char* kLatestReleaseApiUrl = "https://api.github.com/repos/IR1728/onlyArchitect/releases/latest";
constexpr const char* kSettingsAutoCheck = "updates/autoCheck";
constexpr const char* kSettingsSkippedVersion = "updates/skippedVersion";

QNetworkRequest makeGitHubRequest(const QUrl& url, const char* acceptHeader) {
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(30000);
    req.setRawHeader("User-Agent", QString("onlyArchitect-Studio/%1").arg(updater::currentAppVersion()).toUtf8());
    if (acceptHeader && *acceptHeader) {
        req.setRawHeader("Accept", acceptHeader);
    }
    return req;
}

QString formatBytes(qint64 bytes) {
    if (bytes <= 0) return QStringLiteral("0 B");
    const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
    if (mb >= 1.0) return QString::number(mb, 'f', 1) + QStringLiteral(" MB");
    const double kb = static_cast<double>(bytes) / 1024.0;
    return QString::number(kb, 'f', 0) + QStringLiteral(" KB");
}

QString platformUpdateDescription(updater::PlatformKind kind) {
    switch (kind) {
        case updater::PlatformKind::WindowsInstaller:
            return QStringLiteral("Se descargará, verificará (SHA-256) e instalará en segundo plano sin abrir el asistente; la aplicación se reiniciará sola.");
        case updater::PlatformKind::WindowsPortable:
            return QStringLiteral("Se descargará, verificará (SHA-256) y actualizará tu carpeta portable automáticamente antes de reiniciar.");
        case updater::PlatformKind::MacOsAppBundle:
            return QStringLiteral("Se descargará el DMG verificado (SHA-256), se reemplazará onlyArchitect.app automáticamente y la app se reiniciará sola.");
        case updater::PlatformKind::LinuxAppImage:
            return QStringLiteral("Se descargará el AppImage verificado (SHA-256), se reemplazará en sitio automáticamente y la app se reiniciará sola.");
        case updater::PlatformKind::LinuxDeb:
            return QStringLiteral("Se descargará el paquete .deb verificado (SHA-256), se instalará con el diálogo del sistema y la app se reiniciará sola.");
        case updater::PlatformKind::Unknown:
            break;
    }
    return QStringLiteral("Se abrirá la página de descarga oficial de GitHub Releases.");
}

QString findMacAppBundlePath(const QString& exePath) {
    // .../onlyArchitect.app/Contents/MacOS/onlyarchitect-gui -> .../onlyArchitect.app
    const int idx = exePath.indexOf(QStringLiteral(".app/Contents/MacOS/"), 0, Qt::CaseInsensitive);
    if (idx <= 0) return {};
    return exePath.left(idx + 4);
}

} // namespace

namespace updater {

QString currentAppVersion() {
    const QString appVer = QCoreApplication::applicationVersion().trimmed();
    if (!appVer.isEmpty()) return normalizeVersion(appVer);
    return normalizeVersion(QStringLiteral(ONLYARCHITECT_VERSION));
}

QString normalizeVersion(const QString& versionOrTag) {
    QString s = versionOrTag.trimmed();
    if (s.startsWith('v') || s.startsWith('V')) s.remove(0, 1);
    const int dash = s.indexOf('-');
    if (dash > 0) s = s.left(dash);
    return s.trimmed();
}

bool isNewerVersion(const QString& candidateVersion, const QString& currentVersion) {
    const QString candStr = normalizeVersion(candidateVersion);
    const QString currStr = normalizeVersion(currentVersion);
    if (candStr.isEmpty() || currStr.isEmpty()) return false;

    qsizetype candEnd = 0;
    qsizetype currEnd = 0;
    const QVersionNumber cand = QVersionNumber::fromString(candStr, &candEnd);
    const QVersionNumber curr = QVersionNumber::fromString(currStr, &currEnd);
    if (cand.isNull() || curr.isNull() || candEnd == 0 || currEnd == 0) return false;
    return QVersionNumber::compare(cand, curr) > 0;
}

bool isTrustedDownloadUrl(const QUrl& url) {
    if (!url.isValid() || url.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
        return false;
    }
    const QString host = url.host().toLower();
    return host == QStringLiteral("github.com") ||
           host == QStringLiteral("api.github.com") ||
           host.endsWith(QStringLiteral(".github.com")) ||
           host == QStringLiteral("githubusercontent.com") ||
           host.endsWith(QStringLiteral(".githubusercontent.com"));
}

QString expectedAssetName(PlatformKind platform) {
    switch (platform) {
        case PlatformKind::WindowsInstaller: return QStringLiteral("onlyArchitect-Setup-windows-x64.exe");
        case PlatformKind::WindowsPortable: return QStringLiteral("onlyArchitect-windows-x64-portable.zip");
        case PlatformKind::MacOsAppBundle: return QStringLiteral("onlyArchitect-macos-arm64.dmg");
        case PlatformKind::LinuxAppImage: return QStringLiteral("onlyArchitect-linux-x64.AppImage");
        case PlatformKind::LinuxDeb: return QStringLiteral("onlyArchitect-linux-x64.deb");
        case PlatformKind::Unknown: break;
    }
    return {};
}

PlatformKind detectPlatform(const QString& appExePath, const QString& appImageEnv,
                            bool windowsHasUninstaller, const QString& osKey) {
    const QString os = osKey.toLower();
    if (os == QStringLiteral("windows")) {
        return windowsHasUninstaller ? PlatformKind::WindowsInstaller : PlatformKind::WindowsPortable;
    }
    if (os == QStringLiteral("macos")) {
        return !findMacAppBundlePath(appExePath).isEmpty() ? PlatformKind::MacOsAppBundle : PlatformKind::Unknown;
    }
    if (os == QStringLiteral("linux")) {
        if (!appImageEnv.trimmed().isEmpty()) return PlatformKind::LinuxAppImage;
        if (appExePath.startsWith(QStringLiteral("/usr/"))) return PlatformKind::LinuxDeb;
        return PlatformKind::Unknown;
    }
    return PlatformKind::Unknown;
}

PlatformKind detectRuntimePlatform() {
    const QString exePath = QCoreApplication::applicationFilePath();
    const QString appImage = qEnvironmentVariable("APPIMAGE");
#if defined(Q_OS_WIN)
    const QDir appDir = QFileInfo(exePath).dir();
    const bool hasUninstaller = appDir.exists(QStringLiteral("unins000.exe")) ||
                                appDir.exists(QStringLiteral("unins001.exe"));
    return detectPlatform(exePath, appImage, hasUninstaller, QStringLiteral("windows"));
#elif defined(Q_OS_MACOS)
    return detectPlatform(exePath, appImage, false, QStringLiteral("macos"));
#elif defined(Q_OS_LINUX)
    return detectPlatform(exePath, appImage, false, QStringLiteral("linux"));
#else
    return detectPlatform(exePath, appImage, false, QStringLiteral("other"));
#endif
}

std::optional<ReleaseInfo> parseGitHubReleaseJson(const QByteArray& json, PlatformKind platform) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;

    const QJsonObject obj = doc.object();
    if (obj.value(QStringLiteral("draft")).toBool(false)) return std::nullopt;
    if (obj.value(QStringLiteral("prerelease")).toBool(false)) return std::nullopt;

    const QString tag = obj.value(QStringLiteral("tag_name")).toString().trimmed();
    const QString version = normalizeVersion(tag);
    if (version.isEmpty()) return std::nullopt;

    ReleaseInfo info;
    info.tagName = tag;
    info.version = version;
    info.releaseNotes = obj.value(QStringLiteral("body")).toString().trimmed();
    info.htmlUrl = obj.value(QStringLiteral("html_url")).toString().trimmed();

    const QString wantedAsset = expectedAssetName(platform);
    const QJsonArray assets = obj.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue& val : assets) {
        const QJsonObject a = val.toObject();
        const QString name = a.value(QStringLiteral("name")).toString().trimmed();
        const QString url = a.value(QStringLiteral("browser_download_url")).toString().trimmed();
        if (!isTrustedDownloadUrl(QUrl(url))) continue;

        if (!wantedAsset.isEmpty() && name == wantedAsset) {
            info.assetName = name;
            info.assetUrl = url;
            info.assetSize = static_cast<qint64>(a.value(QStringLiteral("size")).toDouble(0.0));
        } else if (name == QStringLiteral("SHA256SUMS.txt")) {
            info.checksumsUrl = url;
        }
    }

    return info;
}

QString parseSha256ForFile(const QByteArray& checksumsContent, const QString& filename) {
    if (filename.trimmed().isEmpty()) return {};
    static const QRegularExpression lineRe(QStringLiteral("^\\s*([0-9A-Fa-f]{64})\\s+[*]?(.+?)\\s*$"));
    const QString text = QString::fromUtf8(checksumsContent);
    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
    for (const QString& line : lines) {
        const auto m = lineRe.match(line);
        if (!m.hasMatch()) continue;
        QString listedName = m.captured(2).trimmed();
        if (listedName.startsWith(QStringLiteral("./"))) listedName.remove(0, 2);
        if (listedName == filename || QFileInfo(listedName).fileName() == filename) {
            return m.captured(1).toLower();
        }
    }
    return {};
}

bool verifyFileSha256(const QString& filePath, const QString& expectedHex) {
    const QString wanted = expectedHex.trimmed().toLower();
    if (wanted.size() != 64) return false;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) return false;

    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) return false;
    const QString actual = QString::fromLatin1(hash.result().toHex()).toLower();
    return actual == wanted;
}

} // namespace updater

AutoUpdater::AutoUpdater(QWidget* parentWindow, QObject* parent)
    : QObject(parent), m_parentWindow(parentWindow), m_net(new QNetworkAccessManager(this)) {}

bool AutoUpdater::autoCheckEnabled() {
    QSettings settings;
    return settings.value(QString::fromLatin1(kSettingsAutoCheck), true).toBool();
}

void AutoUpdater::setAutoCheckEnabled(bool enabled) {
    QSettings settings;
    settings.setValue(QString::fromLatin1(kSettingsAutoCheck), enabled);
}

void AutoUpdater::scheduleStartupCheck() {
    if (!autoCheckEnabled()) return;
    // Never hit the network during offscreen/headless automated GUI tests or CI runs
    if (QGuiApplication::platformName().compare(QStringLiteral("offscreen"), Qt::CaseInsensitive) == 0 ||
        !qEnvironmentVariable("CI").isEmpty() ||
        !qEnvironmentVariable("ONLYARCHITECT_DISABLE_UPDATES").isEmpty()) {
        return;
    }
    QTimer::singleShot(3500, this, [this]() { checkForUpdates(true); });
}

void AutoUpdater::checkForUpdates(bool silent) {
    if (m_checking) return;
    m_checking = true;

    QNetworkRequest req = makeGitHubRequest(QUrl(QString::fromLatin1(kLatestReleaseApiUrl)),
                                            "application/vnd.github+json");
    QNetworkReply* reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, silent]() {
        m_checking = false;
        handleReleaseReply(reply, silent);
    });
}

void AutoUpdater::handleReleaseReply(QNetworkReply* reply, bool silent) {
    if (!reply) return;
    const auto err = reply->error();
    const QString errStr = reply->errorString();
    const QByteArray payload = reply->readAll();
    reply->deleteLater();

    if (err != QNetworkReply::NoError) {
        if (!silent && m_parentWindow) {
            QMessageBox::warning(m_parentWindow, QStringLiteral("Buscar actualizaciones"),
                                 QStringLiteral("No se pudo conectar con GitHub Releases.\n\nDetalle: %1").arg(errStr));
        }
        return;
    }

    const auto platform = updater::detectRuntimePlatform();
    const auto parsed = updater::parseGitHubReleaseJson(payload, platform);
    if (!parsed.has_value()) {
        if (!silent && m_parentWindow) {
            QMessageBox::information(m_parentWindow, QStringLiteral("Buscar actualizaciones"),
                                     QStringLiteral("No se encontró información de publicación estable en GitHub Releases."));
        }
        return;
    }

    const QString currentVer = updater::currentAppVersion();
    if (!updater::isNewerVersion(parsed->version, currentVer)) {
        if (!silent && m_parentWindow) {
            QMessageBox::information(
                m_parentWindow, QStringLiteral("onlyArchitect Studio actualizado"),
                QStringLiteral("Ya estás usando la versión más reciente (v%1).").arg(currentVer));
        }
        return;
    }

    if (silent) {
        QSettings settings;
        const QString skipped = settings.value(QString::fromLatin1(kSettingsSkippedVersion)).toString();
        if (skipped == parsed->version) return;
    }

    showUpdateDialog(*parsed);
}

void AutoUpdater::showUpdateDialog(const updater::ReleaseInfo& info) {
    if (!m_parentWindow) return;

    const auto platform = updater::detectRuntimePlatform();
    const bool canAutoInstall = (platform != updater::PlatformKind::Unknown) && !info.assetUrl.isEmpty();

    auto* dlg = new QDialog(m_parentWindow);
    dlg->setAttribute(Qt::WA_DeleteOnClose, true);
    dlg->setWindowTitle(QStringLiteral("Actualización disponible — onlyArchitect Studio"));
    dlg->setMinimumWidth(520);

    auto* layout = new QVBoxLayout(dlg);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);

    auto* titleLbl = new QLabel(
        QStringLiteral("<h3>Nueva versión v%1 disponible</h3>"
                       "<p>Tu versión actual es <b>v%2</b>.</p>")
            .arg(info.version, updater::currentAppVersion()),
        dlg);
    layout->addWidget(titleLbl);

    auto* modeLbl = new QLabel(platformUpdateDescription(platform), dlg);
    modeLbl->setWordWrap(true);
    setThemedStyleSheet(modeLbl, "color: @onSurfaceVariant; font-size: 12px;");
    layout->addWidget(modeLbl);

    auto* notesBox = new QPlainTextEdit(dlg);
    notesBox->setReadOnly(true);
    notesBox->setMinimumHeight(140);
    notesBox->setPlainText(info.releaseNotes.isEmpty()
                               ? QStringLiteral("Mejoras generales de estabilidad y renderizado UML.")
                               : info.releaseNotes);
    layout->addWidget(notesBox);

    auto* statusLbl = new QLabel(dlg);
    statusLbl->setWordWrap(true);
    statusLbl->hide();
    layout->addWidget(statusLbl);

    auto* progressBar = new QProgressBar(dlg);
    progressBar->setRange(0, 100);
    progressBar->setValue(0);
    progressBar->hide();
    layout->addWidget(progressBar);

    auto* autoCheckBox = new QCheckBox(QStringLiteral("Buscar actualizaciones automáticamente al iniciar"), dlg);
    autoCheckBox->setChecked(autoCheckEnabled());
    connect(autoCheckBox, &QCheckBox::toggled, dlg, [](bool on) { AutoUpdater::setAutoCheckEnabled(on); });
    layout->addWidget(autoCheckBox);

    auto* btnRow = new QHBoxLayout();
    auto* skipBtn = new QPushButton(QStringLiteral("Omitir esta versión"), dlg);
    skipBtn->setAutoDefault(false);
    auto* laterBtn = new QPushButton(QStringLiteral("Más tarde"), dlg);
    laterBtn->setAutoDefault(false);
    auto* updateBtn = new QPushButton(canAutoInstall ? QStringLiteral("Actualizar ahora")
                                                     : QStringLiteral("Abrir descarga en GitHub"),
                                      dlg);
    updateBtn->setAutoDefault(true);
    updateBtn->setDefault(true);
    setThemedStyleSheet(updateBtn,
                        "QPushButton { background: @primary; color: @onPrimary; font-weight: 600; "
                        "padding: 6px 16px; border-radius: 6px; }"
                        "QPushButton:disabled { opacity: 0.5; }");

    btnRow->addWidget(skipBtn);
    btnRow->addStretch();
    btnRow->addWidget(laterBtn);
    btnRow->addWidget(updateBtn);
    layout->addLayout(btnRow);

    connect(skipBtn, &QPushButton::clicked, dlg, [dlg, ver = info.version]() {
        QSettings settings;
        settings.setValue(QString::fromLatin1(kSettingsSkippedVersion), ver);
        dlg->reject();
    });
    connect(laterBtn, &QPushButton::clicked, dlg, &QDialog::reject);

    connect(updateBtn, &QPushButton::clicked, dlg, [this, dlg, info, platform, canAutoInstall,
                                                     statusLbl, progressBar, updateBtn, skipBtn, laterBtn]() {
        if (!canAutoInstall) {
            if (updater::isTrustedDownloadUrl(QUrl(info.htmlUrl))) {
                QDesktopServices::openUrl(QUrl(info.htmlUrl));
            }
            dlg->accept();
            return;
        }

        updateBtn->setEnabled(false);
        skipBtn->setEnabled(false);
        laterBtn->setText(QStringLiteral("Cancelar"));
        statusLbl->show();
        progressBar->show();

        auto startAssetDownload = [this, dlg, info, platform, statusLbl, progressBar, updateBtn, skipBtn, laterBtn](
                                      const QString& expectedSha256) {
            QString targetDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
            if (platform == updater::PlatformKind::LinuxAppImage) {
                const QString appImage = qEnvironmentVariable("APPIMAGE");
                if (!appImage.isEmpty()) {
                    const QString parentDir = QFileInfo(appImage).absolutePath();
                    if (QFileInfo(parentDir).isWritable()) targetDir = parentDir;
                }
            }
            const QString destPath = QDir(targetDir).filePath(
                QStringLiteral("onlyarchitect_update_%1_%2").arg(info.version, info.assetName));
            QFile::remove(destPath);

            auto* outFile = new QFile(destPath, dlg);
            if (!outFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                statusLbl->setText(QStringLiteral("No se pudo crear archivo temporal en: %1").arg(destPath));
                updateBtn->setEnabled(true);
                skipBtn->setEnabled(true);
                outFile->deleteLater();
                return;
            }

            statusLbl->setText(QStringLiteral("Descargando %1...").arg(info.assetName));
            progressBar->setRange(0, info.assetSize > 0 ? 100 : 0);

            QNetworkReply* dlReply = m_net->get(makeGitHubRequest(QUrl(info.assetUrl), "application/octet-stream"));
            dlReply->setParent(dlg);
            connect(laterBtn, &QPushButton::clicked, dlReply, &QNetworkReply::abort);

            connect(dlReply, &QNetworkReply::readyRead, dlg, [dlReply, outFile]() {
                if (outFile->isOpen()) outFile->write(dlReply->readAll());
            });
            connect(dlReply, &QNetworkReply::downloadProgress, dlg,
                    [statusLbl, progressBar, info](qint64 received, qint64 total) {
                        const qint64 effectiveTotal = total > 0 ? total : info.assetSize;
                        if (effectiveTotal > 0) {
                            progressBar->setRange(0, 100);
                            progressBar->setValue(static_cast<int>((received * 100) / effectiveTotal));
                            statusLbl->setText(QStringLiteral("Descargando %1 (%2 / %3)...")
                                                   .arg(info.assetName, formatBytes(received), formatBytes(effectiveTotal)));
                        } else {
                            progressBar->setRange(0, 0);
                            statusLbl->setText(QStringLiteral("Descargando %1 (%2)...")
                                                   .arg(info.assetName, formatBytes(received)));
                        }
                    });

            connect(dlReply, &QNetworkReply::finished, dlg,
                    [this, dlg, dlReply, outFile, destPath, expectedSha256, info,
                     statusLbl, progressBar, updateBtn, skipBtn]() {
                        if (outFile->isOpen()) {
                            outFile->write(dlReply->readAll());
                            outFile->flush();
                            outFile->close();
                        }
                        const auto dlErr = dlReply->error();
                        const QString dlErrStr = dlReply->errorString();
                        dlReply->deleteLater();
                        outFile->deleteLater();

                        if (dlErr != QNetworkReply::NoError) {
                            QFile::remove(destPath);
                            if (dlErr != QNetworkReply::OperationCanceledError) {
                                statusLbl->setText(QStringLiteral("Error al descargar: %1").arg(dlErrStr));
                                updateBtn->setEnabled(true);
                                skipBtn->setEnabled(true);
                            }
                            return;
                        }

                        if (!expectedSha256.isEmpty()) {
                            statusLbl->setText(QStringLiteral("Verificando integridad SHA-256..."));
                            progressBar->setRange(0, 0);
                            QCoreApplication::processEvents();
                            if (!updater::verifyFileSha256(destPath, expectedSha256)) {
                                QFile::remove(destPath);
                                statusLbl->setText(QStringLiteral(
                                    "Error de seguridad: el hash SHA-256 del archivo descargado no coincide. Actualización cancelada."));
                                progressBar->setRange(0, 100);
                                progressBar->setValue(0);
                                updateBtn->setEnabled(true);
                                skipBtn->setEnabled(true);
                                return;
                            }
                        }

                        statusLbl->setText(QStringLiteral("Aplicando actualización v%1...").arg(info.version));
                        QCoreApplication::processEvents();

                        QString applyErr;
                        if (!applyDownloadedUpdate(destPath, info, applyErr)) {
                            statusLbl->setText(applyErr.isEmpty()
                                                   ? QStringLiteral("No se pudo iniciar la actualización.")
                                                   : applyErr);
                            progressBar->setRange(0, 100);
                            updateBtn->setEnabled(true);
                            skipBtn->setEnabled(true);
                            return;
                        }

                        dlg->accept();
                    });
        };

        if (!info.checksumsUrl.isEmpty()) {
            statusLbl->setText(QStringLiteral("Obteniendo firmas SHA256SUMS.txt..."));
            progressBar->setRange(0, 0);
            QNetworkReply* sumReply = m_net->get(makeGitHubRequest(QUrl(info.checksumsUrl), "text/plain"));
            sumReply->setParent(dlg);
            connect(sumReply, &QNetworkReply::finished, dlg,
                    [sumReply, info, statusLbl, progressBar, updateBtn, skipBtn, startAssetDownload]() {
                        const auto err = sumReply->error();
                        const QByteArray body = sumReply->readAll();
                        sumReply->deleteLater();

                        if (err != QNetworkReply::NoError) {
                            statusLbl->setText(QStringLiteral("No se pudo descargar SHA256SUMS.txt para verificar la descarga."));
                            progressBar->setRange(0, 100);
                            updateBtn->setEnabled(true);
                            skipBtn->setEnabled(true);
                            return;
                        }
                        const QString expected = updater::parseSha256ForFile(body, info.assetName);
                        if (expected.isEmpty()) {
                            statusLbl->setText(QStringLiteral("SHA256SUMS.txt no contiene firma para %1.").arg(info.assetName));
                            progressBar->setRange(0, 100);
                            updateBtn->setEnabled(true);
                            skipBtn->setEnabled(true);
                            return;
                        }
                        startAssetDownload(expected);
                    });
        } else {
            startAssetDownload({});
        }
    });

    dlg->show();
}

bool AutoUpdater::applyDownloadedUpdate(const QString& downloadedPath,
                                        const updater::ReleaseInfo& info,
                                        QString& errorOut) {
    Q_UNUSED(info);
    const auto platform = updater::detectRuntimePlatform();
    const qint64 pid = QCoreApplication::applicationPid();

#if defined(Q_OS_WIN)
    if (platform == updater::PlatformKind::WindowsInstaller) {
        const QStringList args = {
            QStringLiteral("/VERYSILENT"),
            QStringLiteral("/SUPPRESSMSGBOXES"),
            QStringLiteral("/NORESTART"),
            QStringLiteral("/CLOSEAPPLICATIONS"),
            QStringLiteral("/RESTARTAPPLICATIONS"),
            QStringLiteral("/SP-")
        };
        if (!QProcess::startDetached(downloadedPath, args)) {
            errorOut = QStringLiteral("No se pudo iniciar el actualizador silencioso de Windows.");
            return false;
        }
        QTimer::singleShot(150, qApp, &QCoreApplication::quit);
        return true;
    }

    if (platform == updater::PlatformKind::WindowsPortable) {
        const QString appDir = QCoreApplication::applicationDirPath();
        const QString exePath = QCoreApplication::applicationFilePath();
        const QString scriptPath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                       .filePath(QStringLiteral("onlyarchitect_portable_update_%1.ps1").arg(pid));
        QFile script(scriptPath);
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            errorOut = QStringLiteral("No se pudo crear el script temporal de actualización portable.");
            return false;
        }
        const QByteArray ps =
            "param([int]$OldPid, [string]$ZipPath, [string]$AppDir, [string]$ExePath)\n"
            "while (Get-Process -Id $OldPid -ErrorAction SilentlyContinue) { Start-Sleep -Milliseconds 250 }\n"
            "$Stage = Join-Path $env:TEMP ('oa_stage_' + $OldPid)\n"
            "if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }\n"
            "Expand-Archive -Path $ZipPath -DestinationPath $Stage -Force\n"
            "$Src = Join-Path $Stage 'onlyArchitect-windows-x64'\n"
            "if (-not (Test-Path $Src)) { $Src = $Stage }\n"
            "Copy-Item -Path (Join-Path $Src '*') -Destination $AppDir -Recurse -Force\n"
            "Remove-Item -Recurse -Force $Stage -ErrorAction SilentlyContinue\n"
            "Remove-Item -Force $ZipPath -ErrorAction SilentlyContinue\n"
            "Start-Process -FilePath $ExePath\n"
            "Remove-Item -Force $PSCommandPath -ErrorAction SilentlyContinue\n";
        script.write(ps);
        script.close();

        const QStringList args = {
            QStringLiteral("-NoProfile"),
            QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
            QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"),
            QStringLiteral("-File"), scriptPath,
            QStringLiteral("-OldPid"), QString::number(pid),
            QStringLiteral("-ZipPath"), QDir::toNativeSeparators(downloadedPath),
            QStringLiteral("-AppDir"), QDir::toNativeSeparators(appDir),
            QStringLiteral("-ExePath"), QDir::toNativeSeparators(exePath)
        };
        if (!QProcess::startDetached(QStringLiteral("powershell.exe"), args)) {
            errorOut = QStringLiteral("No se pudo ejecutar PowerShell para actualizar la versión portable.");
            return false;
        }
        QTimer::singleShot(150, qApp, &QCoreApplication::quit);
        return true;
    }
#elif defined(Q_OS_MACOS)
    if (platform == updater::PlatformKind::MacOsAppBundle) {
        const QString targetApp = findMacAppBundlePath(QCoreApplication::applicationFilePath());
        if (targetApp.isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(downloadedPath));
            return true;
        }
        const QString scriptPath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                       .filePath(QStringLiteral("onlyarchitect_macos_update_%1.sh").arg(pid));
        QFile script(scriptPath);
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            errorOut = QStringLiteral("No se pudo crear el script temporal de actualización de macOS.");
            return false;
        }
        const QByteArray sh =
            "#!/bin/sh\n"
            "set -e\n"
            "OLD_PID=\"$1\"\n"
            "DMG_PATH=\"$2\"\n"
            "TARGET_APP=\"$3\"\n"
            "SELF=\"$0\"\n"
            "while kill -0 \"$OLD_PID\" 2>/dev/null; do sleep 0.2; done\n"
            "MNT=\"$(mktemp -d /tmp/oa_dmg_XXXXXX)\"\n"
            "cleanup() { hdiutil detach \"$MNT\" -quiet 2>/dev/null || true; rmdir \"$MNT\" 2>/dev/null || true; rm -f \"$DMG_PATH\" \"$SELF\" 2>/dev/null || true; }\n"
            "trap cleanup EXIT\n"
            "hdiutil attach -nobrowse -readonly -mountpoint \"$MNT\" \"$DMG_PATH\" >/dev/null\n"
            "SRC_APP=\"$MNT/onlyArchitect.app\"\n"
            "if [ ! -d \"$SRC_APP\" ]; then exit 1; fi\n"
            "PARENT_DIR=\"$(dirname \"$TARGET_APP\")\"\n"
            "if [ -w \"$PARENT_DIR\" ]; then\n"
            "  rm -rf \"${TARGET_APP}.bak\"\n"
            "  mv \"$TARGET_APP\" \"${TARGET_APP}.bak\"\n"
            "  if ditto \"$SRC_APP\" \"$TARGET_APP\"; then\n"
            "    rm -rf \"${TARGET_APP}.bak\"\n"
            "  else\n"
            "    mv \"${TARGET_APP}.bak\" \"$TARGET_APP\"\n"
            "    exit 1\n"
            "  fi\n"
            "else\n"
            "  /usr/bin/osascript - \"$SRC_APP\" \"$TARGET_APP\" <<'OSA'\n"
            "on run argv\n"
            "  set srcApp to quoted form of item 1 of argv\n"
            "  set dstApp to quoted form of item 2 of argv\n"
            "  do shell script \"rm -rf \" & dstApp & \" && /usr/bin/ditto \" & srcApp & \" \" & dstApp with administrator privileges\n"
            "end run\n"
            "OSA\n"
            "fi\n"
            "xattr -dr com.apple.quarantine \"$TARGET_APP\" 2>/dev/null || true\n"
            "open -n \"$TARGET_APP\"\n";
        script.write(sh);
        script.close();
        QFile::setPermissions(scriptPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

        if (!QProcess::startDetached(QStringLiteral("/bin/sh"),
                                     {scriptPath, QString::number(pid), downloadedPath, targetApp})) {
            errorOut = QStringLiteral("No se pudo iniciar el script de actualización en macOS.");
            return false;
        }
        QTimer::singleShot(150, qApp, &QCoreApplication::quit);
        return true;
    }
#elif defined(Q_OS_LINUX)
    if (platform == updater::PlatformKind::LinuxAppImage) {
        const QString appImagePath = qEnvironmentVariable("APPIMAGE");
        if (appImagePath.isEmpty()) {
            errorOut = QStringLiteral("Variable APPIMAGE no definida.");
            return false;
        }
        QFile::setPermissions(downloadedPath,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                              QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                              QFileDevice::ReadOther | QFileDevice::ExeOther);

        const QString scriptPath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                       .filePath(QStringLiteral("onlyarchitect_appimage_update_%1.sh").arg(pid));
        QFile script(scriptPath);
        if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            errorOut = QStringLiteral("No se pudo crear el script temporal de actualización AppImage.");
            return false;
        }
        const QByteArray sh =
            "#!/bin/sh\n"
            "set -e\n"
            "OLD_PID=\"$1\"\n"
            "NEW_IMG=\"$2\"\n"
            "CUR_IMG=\"$3\"\n"
            "SELF=\"$0\"\n"
            "while kill -0 \"$OLD_PID\" 2>/dev/null; do sleep 0.2; done\n"
            "mv -f \"$NEW_IMG\" \"$CUR_IMG\"\n"
            "chmod 755 \"$CUR_IMG\"\n"
            "rm -f \"$SELF\" 2>/dev/null || true\n"
            "exec \"$CUR_IMG\" >/dev/null 2>&1 &\n";
        script.write(sh);
        script.close();
        QFile::setPermissions(scriptPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

        if (!QProcess::startDetached(QStringLiteral("/bin/sh"),
                                     {scriptPath, QString::number(pid), downloadedPath, appImagePath})) {
            errorOut = QStringLiteral("No se pudo iniciar la actualización automática del AppImage.");
            return false;
        }
        QTimer::singleShot(150, qApp, &QCoreApplication::quit);
        return true;
    }

    if (platform == updater::PlatformKind::LinuxDeb) {
        const QString pkexec = QStandardPaths::findExecutable(QStringLiteral("pkexec"));
        const QString aptGet = QStandardPaths::findExecutable(QStringLiteral("apt-get"));
        if (!pkexec.isEmpty() && !aptGet.isEmpty()) {
            const int rc = QProcess::execute(pkexec, {aptGet, QStringLiteral("install"), QStringLiteral("-y"),
                                                      QStringLiteral("--reinstall"), downloadedPath});
            QFile::remove(downloadedPath);
            if (rc != 0) {
                errorOut = QStringLiteral("La instalación del paquete .deb fue cancelada o falló (código %1).").arg(rc);
                return false;
            }
            QProcess::startDetached(QStringLiteral("/usr/bin/onlyarchitect-gui"), {});
            QTimer::singleShot(150, qApp, &QCoreApplication::quit);
            return true;
        }
        // Fallback: open .deb in the system software installer (GNOME Software / Discover)
        QDesktopServices::openUrl(QUrl::fromLocalFile(downloadedPath));
        return true;
    }
#endif

    Q_UNUSED(pid);
    QDesktopServices::openUrl(QUrl::fromLocalFile(downloadedPath));
    return true;
}

} // namespace ea::gui
