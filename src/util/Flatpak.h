#pragma once

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>
#include <QStringList>

// Programs installed from Flathub (SteamOS's Discover, or `flatpak install`),
// which OSD/OS runs as it runs any other: through the launcher Flatpak exports
// for each app (exports/bin/<app id>), which starts it in its sandbox with the
// arguments and environment given (SDL's variables among them; Flatpak resets
// only PATH, LD_*, TMPDIR and the XDG folders). What the sandbox sees of the
// computer is the app's to say: MAME's sees the home folder and reads the
// rest, RetroArch's sees every folder; neither sees /tmp, which is its own, nor
// /usr or /var. So a file of OSD/OS's there, as an AppImage's are (under
// /tmp/.mount_*), is handed over as a copy in the data folder (sharedPath()).
namespace flatpak {

// The installations, as `flatpak run` looks through them: the user's, then the
// system's.
inline QStringList installations() {
    QString user = qEnvironmentVariable("FLATPAK_USER_DIR");
    if (user.isEmpty()) {
        const QString data = qEnvironmentVariable("XDG_DATA_HOME");
        user = (data.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/share") : data) + QStringLiteral("/flatpak");
    }
    QString system = qEnvironmentVariable("FLATPAK_SYSTEM_DIR");
    if (system.isEmpty())
        system = QStringLiteral("/var/lib/flatpak");
    return { user, system };
}

// The launcher of an app installed in one of them, or empty.
inline QString launcher(const QString &appId, const QStringList &places = installations()) {
    for (const QString &place : places) {
        const QFileInfo program(place + QStringLiteral("/exports/bin/") + appId);
        if (program.isFile() && program.isExecutable())
            return program.absoluteFilePath();
    }
    return QString();
}

// A launcher's parts, by where it leads: Flatpak's export of the app's
// deployment, <installation>/app/<id>/<arch>/<branch>/<commit>/export/bin/<id>.
// Empty for any other program.
inline QStringList deploymentOf(const QString &program) {
    const QString canonical = QFileInfo(program).canonicalFilePath();
    if (canonical.isEmpty())
        return {};
    const QStringList parts = canonical.split(QLatin1Char('/'));
    const qsizetype n = parts.size();
    if (n < 9 || parts.at(n - 2) != QLatin1String("bin") || parts.at(n - 3) != QLatin1String("export")
        || parts.at(n - 8) != QLatin1String("app") || parts.at(n - 7) != parts.at(n - 1) || parts.at(n - 1).isEmpty())
        return {};
    return parts;
}

// The app a program is the launcher of ("org.mamedev.MAME"), or empty.
inline QString appIdOf(const QString &program) {
    const QStringList parts = deploymentOf(program);
    return parts.isEmpty() ? QString() : parts.last();
}

// Where the app's own files are on this computer (its /app in the sandbox),
// or empty for a program that isn't an app's launcher.
inline QString filesOf(const QString &program) {
    const QStringList parts = deploymentOf(program);
    return parts.isEmpty() ? QString() : parts.mid(0, parts.size() - 3).join(QLatin1Char('/')) + QStringLiteral("/files");
}

// One of the app's own files (filesOf()) as its sandbox sees it, under /app;
// any other path as it is.
inline QString insidePath(const QString &program, const QString &path) {
    const QString files = filesOf(program);
    if (files.isEmpty())
        return path;
    const QString clean = QDir::cleanPath(path);
    if (clean == files)
        return QStringLiteral("/app");
    return clean.startsWith(files + QLatin1Char('/')) ? QStringLiteral("/app") + clean.mid(files.size()) : path;
}

// The folders every app OSD/OS runs this way sees as they are here: the home
// folder (where the data folder is), and where disks and cards are mounted.
inline QStringList visibleFolders() {
    QStringList folders{ QDir::homePath() };
    const QString home = QFileInfo(QDir::homePath()).canonicalFilePath();
    if (!home.isEmpty() && home != folders.first())
        folders << home;
    folders << QStringLiteral("/run/media") << QStringLiteral("/media") << QStringLiteral("/mnt");
    return folders;
}

inline bool sees(const QString &path, const QStringList &folders = visibleFolders()) {
    const QFileInfo file(path);
    const QString canonical = file.canonicalFilePath();
    const QString where = canonical.isEmpty() ? QDir::cleanPath(file.absoluteFilePath()) : canonical;
    for (const QString &folder : folders) {
        if (where == folder || where.startsWith(folder + QLatin1Char('/')))
            return true;
    }
    return false;
}

// A file for a program to open (a core RetroArch loads): itself where the
// program sees it, or isn't an app's launcher; else its copy in `folder`,
// made anew when the file changes (an update of the AppImage brings another),
// written whole before it takes the old one's place. The file itself if the
// copy can't be made: the program then says it can't open it.
inline QString sharedPath(const QString &program, const QString &path, const QString &folder,
                          const QStringList &folders = visibleFolders()) {
    if (path.isEmpty() || appIdOf(program).isEmpty() || sees(path, folders))
        return path;
    const QFileInfo source(path);
    if (!source.isFile())
        return path;
    const QString copy = folder + QLatin1Char('/') + source.fileName();
    const QFileInfo kept(copy);
    if (kept.isFile() && kept.size() == source.size() && kept.lastModified() == source.lastModified())
        return copy;
    const QString part = copy + QStringLiteral(".part");
    QFile::remove(part);
    QFile written(part);
    if (!QDir().mkpath(folder) || !QFile::copy(path, part) || !written.open(QIODevice::ReadWrite)
        || !written.setFileTime(source.lastModified(), QFileDevice::FileModificationTime)) {
        qWarning("[flatpak] %s couldn't be copied to %s, where %s sees it", qPrintable(path), qPrintable(folder),
                 qPrintable(appIdOf(program)));
        written.close();
        QFile::remove(part);
        return path;
    }
    written.close();
    QFile::remove(copy);
    if (!QFile::rename(part, copy)) {
        QFile::remove(part);
        return path;
    }
    qInfo("[flatpak] %s is handed to %s as %s", qPrintable(path), qPrintable(appIdOf(program)), qPrintable(copy));
    return copy;
}

} // namespace flatpak
