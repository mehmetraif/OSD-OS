#include "Recomp.h"
#include "../../util/FileText.h"
#include <QRegularExpression>
#include <QSysInfo>

namespace recomp {

namespace {

// The version and each archive's SHA-256 (scripts/engines.env, which CMake
// passes in).
constexpr const char *kVersion = OSDOS_RECOMP_VERSION;
constexpr const char *kLinuxArm64Sha256 = OSDOS_RECOMP_LINUX_ARM64_SHA256;
constexpr const char *kLinuxX8664Sha256 = OSDOS_RECOMP_LINUX_X86_64_SHA256;
constexpr const char *kWindowsSha256 = OSDOS_RECOMP_WINDOWS_X64_SHA256;
constexpr const char *kMacosSha256 = OSDOS_RECOMP_MACOS_SHA256;

const QString kLinuxArm64 = QStringLiteral("linux-arm64");
const QString kLinuxX8664 = QStringLiteral("linux-x86_64");
const QString kWindows = QStringLiteral("windows-x64");
const QString kMacos = QStringLiteral("macos");
// The app the macOS release's programs are in, and the launcher.
const QString kApp = QStringLiteral("CPS-2 Recomp.app");
const QString kLauncher = QStringLiteral("cps2recomp-launcher");

} // namespace

QString version() {
    return QLatin1String(kVersion);
}

QString systemOf(const QString &os, const QString &arch) {
    if (os == QLatin1String("linux"))
        return arch == QLatin1String("arm64") || arch == QLatin1String("aarch64") ? kLinuxArm64
             : arch == QLatin1String("x86_64")                                    ? kLinuxX8664
                                                                                   : QString();
    if (os == QLatin1String("windows"))
        return arch == QLatin1String("x86_64") ? kWindows : QString();
    // One program for Apple silicon and Intel alike.
    if (os == QLatin1String("macos"))
        return arch == QLatin1String("arm64") || arch == QLatin1String("x86_64") ? kMacos : QString();
    return QString();
}

QString thisOs() {
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux");
#elif defined(Q_OS_FREEBSD)
    return QStringLiteral("freebsd");
#elif defined(Q_OS_OPENBSD)
    return QStringLiteral("openbsd");
#else
    return QStringLiteral("other");
#endif
}

QString thisSystem() {
    return systemOf(thisOs(), QSysInfo::currentCpuArchitecture());
}

QString unavailableReason(const QString &os, const QString &arch) {
    if (!systemOf(os, arch).isEmpty())
        return QString();
    if (os == QLatin1String("freebsd") || os == QLatin1String("openbsd"))
        return QStringLiteral("CPS-2 Recomp's releases are for Linux, Windows and macOS, not the BSDs");
    if (os == QLatin1String("windows"))
        return QStringLiteral("CPS-2 Recomp's release for Windows is for 64-bit Intel and AMD processors");
    if (os == QLatin1String("linux"))
        return QStringLiteral("CPS-2 Recomp's releases for Linux are for arm64 and x86_64 processors");
    return QStringLiteral("CPS-2 Recomp has no release for this system");
}

QString archiveName(const QString &system) {
    if (system == kLinuxArm64 || system == kLinuxX8664)
        return QStringLiteral("CPS2Recomp-%1.tar.gz").arg(system);
    if (system == kWindows)
        return QStringLiteral("CPS2Recomp-windows-x64.zip");
    if (system == kMacos)
        return QStringLiteral("CPS2Recomp-macOS.zip");
    return QString();
}

QString sha256Of(const QString &system) {
    if (system == kLinuxArm64)
        return QLatin1String(kLinuxArm64Sha256);
    if (system == kLinuxX8664)
        return QLatin1String(kLinuxX8664Sha256);
    if (system == kWindows)
        return QLatin1String(kWindowsSha256);
    if (system == kMacos)
        return QLatin1String(kMacosSha256);
    return QString();
}

QUrl archiveUrl(const QString &system) {
    const QString name = archiveName(system);
    if (name.isEmpty())
        return QUrl();
    return QUrl(QStringLiteral("https://github.com/tmcleroy/cps2recomp/releases/download/v%1/%2").arg(version(), name));
}

QString installFolder(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/cps2recomp");
}

QString programsFolder(const QString &installFolder, const QString &system) {
    return system == kMacos ? installFolder + QLatin1Char('/') + kApp + QStringLiteral("/Contents/MacOS")
                            : installFolder;
}

QString programPath(const QString &installFolder, const QString &system, const QString &id) {
    return programsFolder(installFolder, system) + QLatin1Char('/') + id
           + (system == kWindows ? QStringLiteral(".exe") : QString());
}

QString launcherPath(const QString &installFolder, const QString &system) {
    return programPath(installFolder, system, kLauncher);
}

QString archiveProgram(const QString &system) {
    if (system == kMacos)
        return kApp + QStringLiteral("/Contents/MacOS/") + kLauncher;
    if (archiveName(system).isEmpty())
        return QString();
    return kLauncher + (system == kWindows ? QStringLiteral(".exe") : QString());
}

QString installedVersion(const QString &installFolder, const QString &system) {
    // Beside the programs; in a Mac's app, with its other notices.
    const QString source = system == kMacos
                               ? installFolder + QLatin1Char('/') + kApp + QStringLiteral("/Contents/Resources/SOURCE.txt")
                               : installFolder + QStringLiteral("/SOURCE.txt");
    static const QRegularExpression tag(QStringLiteral(R"(/tree/v([0-9]+(?:\.[0-9]+)+))"));
    const QRegularExpressionMatch match = tag.match(QString::fromUtf8(filetext::readText(source, 4096)));
    return match.hasMatch() ? match.captured(1) : QString();
}

} // namespace recomp
