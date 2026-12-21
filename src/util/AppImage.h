#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QString>

// The Linux AppImage, as the app runs from it. Its runtime mounts the image
// at a new folder each run (/tmp/.mount_OSD-OSxxxxxx, APPDIR) and names the
// image's own file in APPIMAGE. Whatever is kept by the path of a file in the
// mount is kept under another name at every start: Qt's QML cache and
// fontconfig's caches, which grew by one more of each at every start and
// were never read again, and the stamps the app keeps of a program or a file
// to know when it has changed, which never matched. Header only.
namespace appimage {

// Whether the app runs from an AppImage.
inline bool running() {
    return qEnvironmentVariableIsSet("APPIMAGE");
}

// The folder the AppImage is mounted at this run: "" outside one.
inline QString mountPoint() {
    if (!running())
        return {};
    const QString dir = qEnvironmentVariable("APPDIR");
    return QDir::isAbsolutePath(dir) ? QDir::cleanPath(dir) : QString();
}

// `path` (absolute) inside the mount, from the mount's own folder: "/usr/…",
// "" for the mount itself; a null string for a path outside it, or outside an
// AppImage. By its name, or the one its links lead to.
inline QString inside(const QString &path) {
    const QString mount = mountPoint();
    if (mount.isEmpty() || !QDir::isAbsolutePath(path))
        return {};
    const auto under = [](const QString &p, const QString &m) -> QString {
        if (p.isEmpty() || m.isEmpty())
            return {};
        if (p == m)
            return QStringLiteral("");
        return p.startsWith(m + QLatin1Char('/')) ? p.mid(m.size()) : QString();
    };
    const QString byName = under(QDir::cleanPath(path), mount);
    if (!byName.isNull())
        return byName;
    return under(QFileInfo(path).canonicalFilePath(), QFileInfo(mount).canonicalFilePath());
}

// Whether `path` is in the AppImage's mount.
inline bool holds(const QString &path) {
    return !inside(path).isNull();
}

// `path` as it can be named from one run to the next: a file in the mount by
// the AppImage's own file (its path, size and time, which an update changes)
// and its place in the image, "/home/deck/OSD-OS.AppImage@123456:1700000000000/usr/bin/mpv";
// any other path as it is.
inline QString stablePath(const QString &path) {
    const QString place = inside(path);
    if (place.isNull())
        return path;
    const QFileInfo image(qEnvironmentVariable("APPIMAGE"));
    return image.absoluteFilePath() + QLatin1Char('@') + QString::number(image.size()) + QLatin1Char(':')
           + QString::number(image.lastModified().toMSecsSinceEpoch()) + place;
}

// What AppImages before the QML cache was turned off for them and before
// fontconfig's cache was kept per run left in the user's cache folders:
// `qmlCache` (Qt's QML cache, the app's alone: OSD-OS/qmlcache) removed
// whole, and of fontconfig's caches in `fontconfigCache` (~/.cache/fontconfig)
// those of the app's fonts in a mount, by the folder each names, the rest
// left as they are. How many files went.
inline int sweepOldCaches(const QString &qmlCache, const QString &fontconfigCache) {
    int removed = 0;
    if (!qmlCache.isEmpty() && QFileInfo(qmlCache).isDir()) {
        QDirIterator files(qmlCache, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            ++removed;
        }
        if (!QDir(qmlCache).removeRecursively())
            qWarning("[AppImage] The old QML cache could not all be removed: %s", qPrintable(qmlCache));
    }
    // A cache names its folder near its start, after a header of a few
    // dozen bytes: "/tmp/.mount_OSD-OSa1b2c3/usr/share/osdos/assets/fonts".
    static const QRegularExpression ours(
        QStringLiteral("/\\.mount_[^/\\x00]+/usr/share/osdos/assets/fonts\\x00"));
    if (!fontconfigCache.isEmpty()) {
        const QFileInfoList caches = QDir(fontconfigCache).entryInfoList(
            { QStringLiteral("*.cache-*") }, QDir::Files | QDir::NoSymLinks);
        for (const QFileInfo &cache : caches) {
            QFile file(cache.absoluteFilePath());
            if (!file.open(QIODevice::ReadOnly))
                continue;
            const QString head = QString::fromLatin1(file.read(4096));
            file.close();
            if (ours.match(head).hasMatch() && QFile::remove(cache.absoluteFilePath()))
                ++removed;
        }
    }
    return removed;
}

// sweepOldCaches() on the user's own folders, once: a marker in the app's
// cache folder says it was done. Off the app's thread: thousands of files.
inline void sweepOldCachesOnce() {
    const QString appCache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const QString generic = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (appCache.isEmpty())
        return;
    const QString marker = appCache + QStringLiteral("/appimage-caches-swept");
    if (QFileInfo::exists(marker))
        return;
    const int removed = sweepOldCaches(appCache + QStringLiteral("/qmlcache"),
                                       generic.isEmpty() ? QString() : generic + QStringLiteral("/fontconfig"));
    if (removed > 0)
        qInfo("[AppImage] %d file(s) earlier runs left in the cache folders removed", removed);
    QDir().mkpath(appCache);
    QFile done(marker);
    if (done.open(QIODevice::WriteOnly))
        done.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8() + '\n');
}

} // namespace appimage
