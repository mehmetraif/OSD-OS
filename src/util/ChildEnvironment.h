#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QMutex>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <cstring>

// The environment a program OSD/OS starts is given: a script or a game
// (ScriptLauncher), mpv (MpvController, BackgroundMpv, MenuMusic), yt-dlp,
// MAME and RetroArch, and the system's own tools. Header only, as each of
// them builds its own.
//
// Never the app's own environment as it is. Three things in it are the app's
// alone:
//   - Steam's overlay of the other word size in LD_PRELOAD (cleanPreload()).
//   - What the AppImage's AppRun (packaging/linux/AppRun) changed for the
//     bundle's Qt: LD_LIBRARY_PATH into the bundle, QT_QPA_PLATFORM, the Qt
//     Quick Controls style, the Qt paths it took out. A program of the host's
//     given these loads the bundle's libraries in place of its own, or a Qt
//     program of the host's the wrong plugins. AppRun keeps the host's values
//     (OSDOS_HOST_<NAME>, OSDOS_HOST_UNSET), and restoreHost() puts them back.
//   - What the app sets in its own environment for a library in its own
//     process (setForAppAlone()): FONTCONFIG_FILE for libmpv inside the window.
// The AppImage's own programs (its mpv) keep the bundle's libraries.
namespace childenv {

// LD_PRELOAD without the libraries that can't be loaded into a process of
// this word size. Steam's sessions (Gaming Mode, a program started from
// Steam's library) preload both copies of its overlay, ubuntu12_32/ and
// ubuntu12_64/gameoverlayrenderer.so, so as to hook programs of either size,
// and every child inherits them: the dynamic loader prints "ERROR: ld.so:
// object '…gameoverlayrenderer.so' from LD_PRELOAD cannot be preloaded
// (wrong ELF class: ELFCLASS32): ignored." for the copy that doesn't fit,
// which read as the program's own error. Only an entry known to be of the
// other size is dropped: one that can't be read, or that holds a token only
// the loader expands ($LIB, $ORIGIN, $PLATFORM), is kept, and so is the copy
// of the right size, so a program started still gets Steam's overlay.
inline QString sanitizedLdPreload(const QString &value) {
    const char wantClass = (sizeof(void *) == 8) ? 2 : 1;   // ELFCLASS64 : ELFCLASS32
    static const QRegularExpression separators(QStringLiteral("[:\\s]+"));
    QStringList kept;
    const QStringList entries = value.split(separators, Qt::SkipEmptyParts);
    for (const QString &entry : entries) {
        if (!entry.contains(QLatin1Char('$'))) {
            QFile file(entry);
            char header[5];
            if (file.open(QIODevice::ReadOnly) && file.read(header, 5) == 5
                && std::memcmp(header, "\x7f" "ELF", 4) == 0 && header[4] != wantClass)
                continue;
        }
        kept << entry;
    }
    return kept.join(QLatin1Char(':'));
}

// `env`'s LD_PRELOAD cleaned as above, and taken out where nothing is left.
inline void cleanPreload(QProcessEnvironment &env) {
#ifdef Q_OS_LINUX
    const QString preload = env.value(QStringLiteral("LD_PRELOAD"));
    if (preload.isEmpty())
        return;
    const QString cleaned = sanitizedLdPreload(preload);
    if (cleaned == preload)
        return;
    if (cleaned.isEmpty())
        env.remove(QStringLiteral("LD_PRELOAD"));
    else
        env.insert(QStringLiteral("LD_PRELOAD"), cleaned);
#else
    Q_UNUSED(env);
#endif
}

// The variables the app has set in its own environment for itself alone, each
// with what it held before (or that it was unset).
struct OwnVariables {
    struct Before {
        bool set = false;
        QString value;
    };
    QMutex lock;
    QHash<QString, Before> before;
};

inline OwnVariables &ownVariables() {
    static OwnVariables own;
    return own;
}

// `name` set to `value` in the app's own environment, for a library in its
// process that reads it there, and kept from the programs it starts: they get
// what it held before the app first set it.
inline void setForAppAlone(const char *name, const QByteArray &value) {
    OwnVariables &own = ownVariables();
    QMutexLocker locker(&own.lock);
    const QString key = QString::fromLatin1(name);
    if (!own.before.contains(key)) {
        OwnVariables::Before before;
        before.set = qEnvironmentVariableIsSet(name);
        before.value = qEnvironmentVariable(name);
        own.before.insert(key, before);
    }
    qputenv(name, value);
}

// `env`'s variables the app set for itself alone, as they were before.
inline void revertOwn(QProcessEnvironment &env) {
    OwnVariables &own = ownVariables();
    QMutexLocker locker(&own.lock);
    for (auto it = own.before.cbegin(); it != own.before.cend(); ++it) {
        if (it.value().set)
            env.insert(it.key(), it.value().value);
        else
            env.remove(it.key());
    }
}

// The AppImage's folder, where `env` is the environment its AppRun set up
// (OSDOS_BUNDLE, beside the host's values it kept): "" for any other install.
inline QString bundleOf(const QProcessEnvironment &env) {
    if (env.value(QStringLiteral("OSDOS_HOST_SAVED")) != QLatin1String("1"))
        return {};
    const QString bundle = env.value(QStringLiteral("OSDOS_BUNDLE"));
    return QDir::isAbsolutePath(bundle) ? QDir::cleanPath(bundle) : QString();
}

// Whether `path` is in the folder `dir` (both absolute), by name or once
// links are followed: the app finds its own mpv by the path /proc/self/exe
// gives, which has none.
inline bool isWithin(const QString &path, const QString &dir) {
    if (dir.isEmpty() || !QDir::isAbsolutePath(path))
        return false;
    const auto inside = [](const QString &p, const QString &d) {
        return !p.isEmpty() && !d.isEmpty() && p.startsWith(d + QLatin1Char('/'));
    };
    return inside(QDir::cleanPath(path), QDir::cleanPath(dir))
        || inside(QFileInfo(path).canonicalFilePath(), QFileInfo(dir).canonicalFilePath());
}

// Whether `program` is one of the bundle's own, built with its libraries: a
// program (an ELF file, not a script) in the bundle's folder `bundle`. Its
// scripts (web-player.sh) are the host's shell's, and start the host's
// programs.
inline bool isBundled(const QString &program, const QString &bundle) {
    if (!isWithin(program, bundle))
        return false;
    QFile file(program);
    char magic[4];
    return file.open(QIODevice::ReadOnly) && file.read(magic, 4) == 4
           && std::memcmp(magic, "\x7f" "ELF", 4) == 0;
}

// `env` as the host had it before the AppImage's AppRun changed it: each
// variable AppRun kept back as it was (OSDOS_HOST_<NAME>; unset for a name in
// OSDOS_HOST_UNSET), the record and the AppImage's own variables (APPDIR,
// APPIMAGE, ARGV0, OWD, OSDOS_BUNDLE) taken out, and nothing of the bundle
// left in LD_LIBRARY_PATH. Outside an AppImage there is no record and nothing
// of this to do. In both, the variables the app set for itself alone as they
// were, and LD_PRELOAD cleaned.
inline void restoreHost(QProcessEnvironment &env) {
    const QString bundle = bundleOf(env);
    if (env.value(QStringLiteral("OSDOS_HOST_SAVED")) == QLatin1String("1")) {
        static const QString prefix = QStringLiteral("OSDOS_HOST_");
        const QStringList unset = env.value(QStringLiteral("OSDOS_HOST_UNSET"))
                                      .split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const QStringList keys = env.keys();
        for (const QString &key : keys) {
            if (!key.startsWith(prefix))
                continue;
            const QString name = key.mid(prefix.size());
            if (name != QLatin1String("SAVED") && name != QLatin1String("UNSET"))
                env.insert(name, env.value(key));
            env.remove(key);
        }
        for (const QString &name : unset)
            env.remove(name);
        for (const char *name : { "APPDIR", "APPIMAGE", "ARGV0", "OWD", "OSDOS_BUNDLE" })
            env.remove(QString::fromLatin1(name));
    }
    // The host's own value back, nothing of the bundle should be in it; but
    // one of the bundle's programs may have added its folders on its way.
    if (!bundle.isEmpty() && env.contains(QStringLiteral("LD_LIBRARY_PATH"))) {
        QStringList kept;
        const QStringList entries = env.value(QStringLiteral("LD_LIBRARY_PATH")).split(QLatin1Char(':'));
        for (const QString &entry : entries) {
            if (QDir::cleanPath(entry) != bundle && !isWithin(entry, bundle))
                kept << entry;
        }
        if (kept.join(QString()).isEmpty())
            env.remove(QStringLiteral("LD_LIBRARY_PATH"));
        else
            env.insert(QStringLiteral("LD_LIBRARY_PATH"), kept.join(QLatin1Char(':')));
    }
    revertOwn(env);
    cleanPreload(env);
}

// The environment to start `program` with, from `base` (the app's own): the
// host's (restoreHost()), but for a program of the AppImage's own
// (isBundled()), which needs the bundle's libraries as the app does (its
// mpv): the app's, with the variables the app set for itself alone as they
// were and LD_PRELOAD cleaned. The caller adds what is the program's own.
inline QProcessEnvironment forProgram(const QString &program, QProcessEnvironment base) {
    if (isBundled(program, bundleOf(base))) {
        revertOwn(base);
        cleanPreload(base);
    } else {
        restoreHost(base);
    }
    return base;
}

inline QProcessEnvironment forProgram(const QString &program) {
    return forProgram(program, QProcessEnvironment::systemEnvironment());
}

} // namespace childenv
