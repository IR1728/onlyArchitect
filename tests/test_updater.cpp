#include <QApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <cassert>
#include <iostream>
#include "AutoUpdater.hpp"

int main(int argc, char* argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);

    using namespace ea::gui::updater;

    // 1. Version normalization & semantic comparison
    assert(normalizeVersion("v1.0.6") == "1.0.6");
    assert(normalizeVersion("V2.3.4-rc1") == "2.3.4");
    assert(isNewerVersion("v1.0.7", "1.0.6"));
    assert(isNewerVersion("1.0.10", "1.0.9"));
    assert(isNewerVersion("2.0.0", "1.9.99"));
    assert(!isNewerVersion("1.0.6", "1.0.6"));
    assert(!isNewerVersion("v1.0.5", "1.0.6"));
    assert(!isNewerVersion("invalid", "1.0.6"));
    std::cout << "  ✓ Semantic version comparison\n";

    // 2. HTTPS & GitHub host allowlist
    assert(isTrustedDownloadUrl(QUrl("https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-Setup-windows-x64.exe")));
    assert(isTrustedDownloadUrl(QUrl("https://objects.githubusercontent.com/github-production-release-asset/12345")));
    assert(isTrustedDownloadUrl(QUrl("https://release-assets.githubusercontent.com/asset")));
    assert(!isTrustedDownloadUrl(QUrl("http://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/a.exe")));
    assert(!isTrustedDownloadUrl(QUrl("https://evil.example.com/onlyArchitect.exe")));
    assert(!isTrustedDownloadUrl(QUrl("https://github.com.evil.example/onlyArchitect.exe")));
    std::cout << "  ✓ Trusted HTTPS download URL validation\n";

    // 3. Runtime platform detection across Windows, macOS, and Linux
    assert(detectPlatform("C:/Users/u/AppData/Local/Programs/onlyArchitect/onlyarchitect-gui.exe", "", true, "windows")
           == PlatformKind::WindowsInstaller);
    assert(detectPlatform("D:/Portable/onlyarchitect-gui.exe", "", false, "windows")
           == PlatformKind::WindowsPortable);
    assert(detectPlatform("/Applications/onlyArchitect.app/Contents/MacOS/onlyarchitect-gui", "", false, "macos")
           == PlatformKind::MacOsAppBundle);
    assert(detectPlatform("/tmp/.mount_oa/usr/bin/onlyarchitect-gui", "/home/u/onlyArchitect-linux-x64.AppImage", false, "linux")
           == PlatformKind::LinuxAppImage);
    assert(detectPlatform("/usr/bin/onlyarchitect-gui", "", false, "linux")
           == PlatformKind::LinuxDeb);
    assert(detectPlatform("/home/u/onlyArchitect/build/onlyarchitect-gui", "", false, "linux")
           == PlatformKind::Unknown);
    std::cout << "  ✓ Platform detection (Win Setup/Portable, macOS .app, Linux AppImage/.deb)\n";

    // 4. GitHub Release JSON parsing per platform + draft/prerelease filtering
    const QByteArray sampleJson = R"json({
        "tag_name": "v1.0.7",
        "draft": false,
        "prerelease": false,
        "html_url": "https://github.com/IR1728/onlyArchitect/releases/tag/v1.0.7",
        "body": "### Novedades\n- Mejoras de renderizado UML",
        "assets": [
            {"name": "onlyArchitect-Setup-windows-x64.exe", "size": 52428800,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-Setup-windows-x64.exe"},
            {"name": "onlyArchitect-windows-x64-portable.zip", "size": 58000000,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-windows-x64-portable.zip"},
            {"name": "onlyArchitect-macos-arm64.dmg", "size": 49000000,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-macos-arm64.dmg"},
            {"name": "onlyArchitect-linux-x64.AppImage", "size": 61000000,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-linux-x64.AppImage"},
            {"name": "onlyArchitect-linux-x64.deb", "size": 12000000,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/onlyArchitect-linux-x64.deb"},
            {"name": "SHA256SUMS.txt", "size": 512,
             "browser_download_url": "https://github.com/IR1728/onlyArchitect/releases/download/v1.0.7/SHA256SUMS.txt"}
        ]
    })json";

    auto winInfo = parseGitHubReleaseJson(sampleJson, PlatformKind::WindowsInstaller);
    assert(winInfo.has_value());
    assert(winInfo->version == "1.0.7");
    assert(winInfo->assetName == "onlyArchitect-Setup-windows-x64.exe");
    assert(winInfo->assetSize == 52428800);
    assert(!winInfo->checksumsUrl.isEmpty());

    auto macInfo = parseGitHubReleaseJson(sampleJson, PlatformKind::MacOsAppBundle);
    assert(macInfo.has_value() && macInfo->assetName == "onlyArchitect-macos-arm64.dmg");

    auto appImgInfo = parseGitHubReleaseJson(sampleJson, PlatformKind::LinuxAppImage);
    assert(appImgInfo.has_value() && appImgInfo->assetName == "onlyArchitect-linux-x64.AppImage");

    auto debInfo = parseGitHubReleaseJson(sampleJson, PlatformKind::LinuxDeb);
    assert(debInfo.has_value() && debInfo->assetName == "onlyArchitect-linux-x64.deb");

    const QByteArray draftJson = R"json({"tag_name":"v1.0.8","draft":true,"prerelease":false,"assets":[]})json";
    assert(!parseGitHubReleaseJson(draftJson, PlatformKind::WindowsInstaller).has_value());
    const QByteArray preJson = R"json({"tag_name":"v1.0.8-beta","draft":false,"prerelease":true,"assets":[]})json";
    assert(!parseGitHubReleaseJson(preJson, PlatformKind::WindowsInstaller).has_value());
    std::cout << "  ✓ GitHub Release JSON parsing across all 5 assets + draft/prerelease filter\n";

    // 5. SHA256SUMS.txt parsing + cryptographic file verification & tamper rejection
    const QString tmpFile = QDir::temp().filePath("onlyarchitect_test_sha256_payload.bin");
    {
        QFile f(tmpFile);
        assert(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
        f.write("onlyArchitect release payload bytes 12345");
        f.close();
    }
    const QString expectedHash = QString::fromLatin1(
        QCryptographicHash::hash("onlyArchitect release payload bytes 12345", QCryptographicHash::Sha256).toHex());
    const QByteArray sums = QString(
        "0000000000000000000000000000000000000000000000000000000000000000  other.bin\n"
        "%1  onlyArchitect-Setup-windows-x64.exe\n"
        "%1 *./onlyArchitect-macos-arm64.dmg\n").arg(expectedHash.toUpper()).toUtf8();

    assert(parseSha256ForFile(sums, "onlyArchitect-Setup-windows-x64.exe") == expectedHash);
    assert(parseSha256ForFile(sums, "onlyArchitect-macos-arm64.dmg") == expectedHash);
    assert(parseSha256ForFile(sums, "nonexistent.exe").isEmpty());
    assert(verifyFileSha256(tmpFile, expectedHash));
    QString tamperedHash = expectedHash;
    tamperedHash[0] = (tamperedHash[0] == '0') ? '1' : '0';
    assert(!verifyFileSha256(tmpFile, tamperedHash));
    QFile::remove(tmpFile);
    std::cout << "  ✓ SHA256SUMS.txt parsing & cryptographic integrity verification\n";

    std::cout << "==========================================\n";
    std::cout << " ALL AUTO-UPDATER TESTS PASSED!\n";
    std::cout << "==========================================\n";
    return 0;
}
