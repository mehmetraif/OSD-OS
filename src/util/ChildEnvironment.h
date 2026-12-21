#pragma once
#include <QFile>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <cstring>

// The environment a program OSD/OS starts is given: a script or a game
// (ScriptLauncher), mpv (MpvController, BackgroundMpv, MenuMusic), yt-dlp
// and RetroArch's sign-in. Header only, as each of them builds its own.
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

// The environment to start `program` with: the app's own, its LD_PRELOAD
// cleaned (cleanPreload()). The caller adds what is the program's own.
inline QProcessEnvironment forProgram(const QString &program) {
    Q_UNUSED(program);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    cleanPreload(env);
    return env;
}

} // namespace childenv
