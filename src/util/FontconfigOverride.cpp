#include "FontconfigOverride.h"
#include "AppImage.h"
#include "AtomicFile.h"
#include "RuntimeFiles.h"

#include <QDir>
#include <QMutex>
#include <QMutexLocker>

namespace fcoverride {

QString write(const QString &fontsDir) {
    // Among the run's files (util/RuntimeFiles.h), not under a fixed name in
    // the temp folder, where another account could put its own first.
    const QString path = runtimefiles::path(QStringLiteral("osdos-fonts.conf"));
    if (path.isEmpty())
        return {};
    // fontconfig keeps what it found in a folder of fonts in a cache named by
    // the folder's path, in the first cache folder it can write to: the
    // user's (~/.cache/fontconfig) after the system's configuration. An
    // AppImage's fonts are at a new path each run (its mount), so every start
    // left one more cache there, never read again. Theirs goes in a cache
    // folder of the run's own first, among the run's files, emptied as the
    // run first writes this file: fontconfig reads the other caches from
    // where they are, and writes there only what it has to make again.
    QString cacheDir;
    if (appimage::holds(fontsDir)) {
        static QMutex mutex;
        static bool emptied = false;
        const QMutexLocker locker(&mutex);
        const QString cache = runtimefiles::path(QStringLiteral("osdos-fontconfig"));
        if (!cache.isEmpty() && !emptied)
            emptied = QDir(cache).removeRecursively();
        if (!cache.isEmpty() && QDir().mkpath(cache))
            cacheDir = QStringLiteral("  <cachedir>%1</cachedir>\n").arg(cache.toHtmlEscaped());
    }
    const QByteArray config = (QStringLiteral(
        "<?xml version=\"1.0\"?>\n"
        "<!DOCTYPE fontconfig SYSTEM \"fonts.dtd\">\n"
        "<fontconfig>\n")
        + cacheDir + QString(
        "  <dir>%1</dir>\n"
        "  <include ignore_missing=\"yes\">/etc/fonts/fonts.conf</include>\n"
        "  <include ignore_missing=\"yes\">/usr/local/etc/fonts/fonts.conf</include>\n"   // FreeBSD's
        "</fontconfig>\n"
    ).arg(fontsDir.toHtmlEscaped())).toUtf8();   // an & or < in the path is XML's
    // One cut short is no configuration at all: mpv is given none then, and
    // keeps the system's fonts.
    return writeFileAnew(path, config) ? path : QString();
}

} // namespace fcoverride
