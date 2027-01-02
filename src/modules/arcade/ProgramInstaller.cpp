#include "ProgramInstaller.h"
#include "Http.h"
#include "Libretro.h"
#include "Mame.h"
#include "Recomp.h"
#include "../../util/BackgroundWork.h"
#include "../../util/Disc.h"
#include "../../util/SevenZip.h"
#include "../../util/TarGz.h"
#include "../../util/DurableFile.h"
#include "../../util/ZipFiles.h"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPromise>
#include <QScopeGuard>
#include <QStorageInfo>
#include <QSysInfo>
#include <QThread>
#include <QVersionNumber>
#include <QWaitCondition>
#include <QtConcurrent/QtConcurrentRun>

namespace {

// Every file and folder under path on the disk, links aside, and path
// itself: "" once they are, else which one couldn't be and why. Before an
// unpacked program goes over the one before, which a power cut after the
// rename would otherwise leave short with nothing to go back to. Nothing to
// do where syncPath() is none (Windows). pace: asked between two files.
QString syncTree(const QString &path, background::Pace &pace) {
#ifdef Q_OS_UNIX
    QDirIterator it(path, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.isSymLink())
            continue;
        if (!pace.go())
            return QStringLiteral("Stopped");
        if (const QString why = syncPath(info.filePath(), info.isDir()); !why.isEmpty())
            return info.filePath() + QStringLiteral(": ") + why;
    }
    if (const QString why = syncPath(path, true); !why.isEmpty())
        return path + QStringLiteral(": ") + why;
#else
    Q_UNUSED(path)
    Q_UNUSED(pace)
#endif
    return QString();
}

// A folder renamed (moved into place, or set aside). On Windows a refusal is
// tried again for a while: an antivirus reads the files just unpacked (the
// programs and their DLLs) and holds them open meanwhile, and a folder with
// a file open in it can't be renamed. Off the GUI thread (unpack()).
#ifdef Q_OS_WIN
constexpr int kRenameTries = 40;
constexpr int kRenameRetryMs = 250;
#endif
bool renameFolder(const QString &from, const QString &to) {
#ifdef Q_OS_WIN
    for (int tries = 1;; ++tries) {
        if (QDir().rename(from, to))
            return true;
        // Gone, or something in the way: no wait makes it work.
        if (tries >= kRenameTries || !QFileInfo::exists(from) || QFileInfo::exists(to))
            return false;
        QThread::msleep(kRenameRetryMs);
    }
#else
    return QDir().rename(from, to);
#endif
}

// Both are folders of their own, not links.
bool bothFolders(const QString &a, const QString &b) {
    const QFileInfo one(a), two(b);
    return one.isDir() && !one.isSymLink() && two.isDir() && !two.isSymLink();
}

// What of the folder `from` the folder `into` hasn't is moved into it,
// folder by folder; a file both have stays where it is (`into`'s is the
// one in use). True once nothing is left of `from`, which is then removed.
bool mergeInto(const QString &from, const QString &into) {
    bool all = true;
    const QFileInfoList entries = QDir(from).entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                           | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : entries) {
        const QString there = into + QLatin1Char('/') + entry.fileName();
        const QFileInfo target(there);
        if (!target.exists() && !target.isSymLink()) {
            if (!QDir().rename(entry.filePath(), there))
                all = false;
        } else if (bothFolders(entry.filePath(), there)) {
            if (!mergeInto(entry.filePath(), there))
                all = false;
        } else {
            all = false;
        }
    }
    return all && QDir().rmdir(from);
}

// The versions every OSD/OS machine plays with (scripts/engines.env, which
// CMake passes in): the OSD/OS image's, Debian trixie's mame and retroarch,
// the lowest any distribution has, for the sets the games are made of and
// for playing together over the network. They rise with that floor.
constexpr const char *kRetroArchVersion = OSDOS_RETROARCH_VERSION;
constexpr const char *kMameVersion = OSDOS_MAME_VERSION;
// The SHA-256 each one's Windows download has (scripts/engines.env), checked
// before anything of it is unpacked: MAME's from its release's SHA256SUMS,
// RetroArch's that of the file libretro's build server has, as libretro
// publishes none.
constexpr const char *kRetroArchSha256 = OSDOS_RETROARCH_WIN_SHA256;
constexpr const char *kMameSha256 = OSDOS_MAME_WIN_SHA256;

// The progress the download reaches, the unpacking after it.
constexpr int kDownloadDone = 90;
// A download given up on once nothing has come for this long, and the
// archive once it is bigger than this (RetroArch's some 200 MB, MAME's 100).
constexpr int kDownloadTimeoutMs = 60000;
constexpr qint64 kArchiveMaxBytes = 512 * 1024 * 1024;
// The archive unpacked is refused beyond this (some 540 MB for RetroArch,
// 500 for MAME), as is a solid block of it the SDK would have to hold in
// memory whole (380 MB, the bigger of RetroArch's two).
constexpr qint64 kUnpackedMaxBytes = qint64(3) * 1024 * 1024 * 1024;
constexpr qint64 kBlockMaxBytes = qint64(1536) * 1024 * 1024;

QString noRoom(qint64 needed, qint64 free) {
    const auto gigabytes = [](qint64 bytes) { return QString::number(double(bytes) / 1e9, 'f', 1); };
    // In memory, where removing things would not make the room.
    if (disc::running()) {
        return QStringLiteral("Install OSD/OS to a disk first, in Settings → System → Install to Disk: it runs from the"
                              " disc now, in memory, with %2 GB free, and this needs %1 GB")
            .arg(gigabytes(needed), gigabytes(free));
    }
    return QStringLiteral("No room on the disk: it needs %1 GB free, and %2 GB are. Remove an engine you don't play in,"
                          " or files you don't need")
        .arg(gigabytes(needed), gigabytes(free));
}

// How an archive is unpacked, by its name's ending: a 7z (or MAME's
// self-extracting one), a .tar.gz or a zip.
enum class Format { SevenZip, TarGz, Zip };
Format formatOf(const QString &name) {
    if (name.endsWith(QLatin1String(".tar.gz"), Qt::CaseInsensitive)
        || name.endsWith(QLatin1String(".tgz"), Qt::CaseInsensitive))
        return Format::TarGz;
    if (name.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
        return Format::Zip;
    return Format::SevenZip;
}

// Whether this is a machine the two are built for.
bool windows64() {
#if defined(Q_OS_WIN)
    return QSysInfo::currentCpuArchitecture() == QLatin1String("x86_64");
#else
    return false;
#endif
}

// The file's SHA-256 in lower-case hexadecimal, or "" when it can't be read
// (or pace, asked between two pieces of it, has ended).
QString sha256Of(const QString &path, background::Pace &pace) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray piece(4 << 20, '\0');
    qint64 read = 0;
    while ((read = file.read(piece.data(), piece.size())) > 0) {
        hash.addData(QByteArrayView(piece.constData(), read));
        if (!pace.go())
            return QString();
    }
    if (read < 0)
        return QString();
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace

ProgramInstaller::Source ProgramInstaller::retroarch(const QString &dataRoot) {
    // The build server keeps every stable version's Windows build:
    // stable/<version>/windows/x86_64/RetroArch.7z, RetroArch-Win64 in it.
    Source source;
    source.name = QStringLiteral("RetroArch");
    source.version = QLatin1String(kRetroArchVersion);
    source.available = windows64();
    source.archive = QUrl(QStringLiteral("https://buildbot.libretro.com/stable/%1/windows/x86_64/RetroArch.7z")
                              .arg(source.version));
    source.sha256 = QLatin1String(kRetroArchSha256);
    source.program = QStringLiteral("retroarch.exe");
    source.target = QFileInfo(libretro::downloadedRetroArch(dataRoot)).absolutePath();
    return source;
}

QString ProgramInstaller::mameWindowsFile(const QString &version) {
    // mamedev's release mameNNNN has the 64-bit Windows build as
    // mameNNNNb_64bit.exe up to 0.280 and as mameNNNNb_x64.exe from 0.281,
    // when an ARM build (mameNNNNb_arm64.exe) came beside it.
    const QString tag = QStringLiteral("mame") + QString(version).remove(QLatin1Char('.'));
    const bool x64 = QVersionNumber::fromString(version) >= QVersionNumber(0, 281);
    return tag + (x64 ? QStringLiteral("b_x64.exe") : QStringLiteral("b_64bit.exe"));
}

ProgramInstaller::Source ProgramInstaller::mame(const QString &dataRoot) {
    // mamedev's release of the version: its 64-bit Windows build
    // (mameWindowsFile()), a self-extracting archive with mame.exe at its
    // top, beside the sources (mameNNNNs.exe). 0.276 has no ARM build.
    Source source;
    source.name = QStringLiteral("MAME");
    source.version = QLatin1String(kMameVersion);
    source.available = windows64();
    const QString tag = QStringLiteral("mame") + QString(source.version).remove(QLatin1Char('.'));
    source.archive = QUrl(QStringLiteral("https://github.com/mamedev/mame/releases/download/%1/%2")
                              .arg(tag, mameWindowsFile(source.version)));
    source.sha256 = QLatin1String(kMameSha256);
    source.program = QStringLiteral("mame.exe");
    source.target = QFileInfo(mame::downloadedMame(dataRoot)).absolutePath();
    return source;
}

ProgramInstaller::Source ProgramInstaller::recomp(const recomp::Project &project, const QString &dataRoot,
                                                  const QString &system) {
    // The project's release of the version engines.env pins: one archive a
    // system, its folder (CPS2Recomp/) in Linux's .tar.gz and Windows' zip
    // with a program per game beside the launcher, its app ("CPS-2
    // Recomp.app") in macOS's zip with them in its Contents/MacOS. The
    // folder the launcher is in goes into place: the release's folder, or
    // for macOS the archive's top, the app in it. Its user folder and
    // portable.txt are the player's and stay as an update replaces the
    // rest, as its own launcher's updates keep them, and so do the copies of
    // sets OSD/OS has made for its programs (recomp::copiesFolder()), which
    // the next check takes away where the new version doesn't need them.
    Source source;
    source.name = project.name;
    source.version = project.version;
    // Never one unchecked: a system the release engines.env pins has no
    // archive for has no SHA-256 there, and isn't available.
    source.available = !recomp::archiveName(project, system).isEmpty() && !recomp::sha256Of(project, system).isEmpty();
    source.archive = recomp::archiveUrl(project, system);
    source.sha256 = recomp::sha256Of(project, system);
    source.program = recomp::archiveProgram(project, system);
    source.target = recomp::installFolder(project, dataRoot);
    source.keep = { QStringLiteral("user"), QStringLiteral("portable.txt"), QStringLiteral("sets") };
    source.touch = { QStringLiteral("portable.txt") };
    // 350 MB to over 1 GB (Neogecomp 1.2.0's 160 games), and some three
    // times that unpacked, with room to grow.
    source.archiveMaxBytes = qint64(4) * 1024 * 1024 * 1024;
    source.unpackedMaxBytes = qint64(12) * 1024 * 1024 * 1024;
    // A .tar.gz's come out packed where the disk is short, a little bigger
    // than the archive, which is given back to the disk as they do where
    // the system can; a zip's (Windows' and macOS's) come out whole.
    source.packs = recomp::packs(system);
    source.room = !source.packs ? 3.8 : targz::consumes() ? 1.25 : 2.25;
    return source;
}

Installer::Installer(QObject *parent)
    : QObject(parent), m_nam(new QNetworkAccessManager(this)), m_watcher(new QFutureWatcher<QString>(this))
{
    connect(m_watcher, &QFutureWatcherBase::finished, this, [this] {
        const QFuture<QString> future = m_watcher->future();
        const QString error = future.resultCount() > 0 ? future.resultAt(0) : QString();
        if (!error.isEmpty()) {
            fail(error);
            return;
        }
        m_running = false;
        setProgress(100);
        emit finished(true, future.resultCount() > 1 ? future.resultAt(1) : QString());
    });
}

void Installer::begin() {
    m_running = true;
    m_progress = 0;
    emit progressChanged();
}

void Installer::setProgress(int progress) {
    if (progress == m_progress)
        return;
    m_progress = progress;
    emit progressChanged();
}

void Installer::fail(const QString &message) {
    qWarning("[Arcade] %s's download failed: %s", qPrintable(what()), qPrintable(message));
    removeParts();
    m_running = false;
    emit finished(false, message);
}

void Installer::stopped() {
    m_running = false;
    m_progress = 0;
}

std::function<qint64(const QString &)> ProgramInstaller::freeSpace = [](const QString &folder) {
    return QStorageInfo(folder).bytesAvailable();
};

struct ProgramInstaller::Place {
    QMutex mutex;
    QWaitCondition changed;
    bool held = false;     // a game of the version in place plays
    bool taken = false;    // the new one is going into place
    bool closed = false;   // the app closes: nothing goes into place any more

    // Waits for the game to end; false once the app closes.
    bool take() {
        QMutexLocker lock(&mutex);
        while (held && !closed)
            changed.wait(&mutex);
        taken = !closed;
        return taken;
    }
    void leave() {
        QMutexLocker lock(&mutex);
        taken = false;
    }
};

ProgramInstaller::ProgramInstaller(QObject *parent)
    : Installer(parent), m_place(std::make_shared<Place>()), m_pace(std::make_shared<background::Pace>())
{
    connect(m_watcher, &QFutureWatcherBase::progressValueChanged, this, &ProgramInstaller::setProgress);
}

ProgramInstaller::~ProgramInstaller() {
    // One being unpacked, or that waits for a game to end: no longer.
    m_pace->end();
    QMutexLocker lock(&m_place->mutex);
    m_place->closed = true;
    m_place->changed.wakeAll();
}

bool ProgramInstaller::hold() {
    QMutexLocker lock(&m_place->mutex);
    m_place->held = !m_place->taken;
    return m_place->held;
}

void ProgramInstaller::release() {
    QMutexLocker lock(&m_place->mutex);
    m_place->held = false;
    m_place->changed.wakeAll();
}

void ProgramInstaller::keepPace() {
    m_pace->setResting(m_source.unasked || m_screenTaken);
    m_pace->setHalted(m_source.unasked && m_screenTaken);
}

void ProgramInstaller::setScreenTaken(bool taken) {
    if (taken == m_screenTaken)
        return;
    m_screenTaken = taken;
    keepPace();
    if (!running() || !m_source.unasked)
        return;
    if (!taken) {
        if (std::exchange(m_fetchLater, false))
            fetchArchive(m_source.archive);
        return;
    }
    if (!fetching())
        return;
    // What came of it stays, for the rest to be asked for after
    // (util/PartialDownload.h).
    qInfo("[Arcade] %s's download waits: a video or a game has the screen", qPrintable(what()));
    m_fetchLater = true;
    while (QNetworkReply *reply = fetching())
        reply->abort();
}

QNetworkReply *ProgramInstaller::fetching() const {
    const QList<QNetworkReply *> replies = m_nam->findChildren<QNetworkReply *>();
    for (QNetworkReply *reply : replies) {
        if (reply->isRunning())
            return reply;
    }
    return nullptr;
}

QString ProgramInstaller::archivePart() const {
    switch (formatOf(m_source.archive.fileName())) {
    case Format::TarGz: return m_source.target + QStringLiteral(".tar.gz.part");
    case Format::Zip: return m_source.target + QStringLiteral(".zip.part");
    case Format::SevenZip: break;
    }
    return m_source.target + QStringLiteral(".7z.part");
}

void ProgramInstaller::removeLeftovers(const QString &target, const QUrl &keep) {
    for (const char *suffix : { ".7z.part", ".tar.gz.part", ".zip.part" }) {
        const QString part = target + QLatin1String(suffix);
        if (keep.isEmpty() || !partial::kept(part, keep))
            partial::remove(part);
    }
    QDir(target + QStringLiteral(".part")).removeRecursively();
}

QString ProgramInstaller::unpackFolder() const {
    return m_source.target + QStringLiteral(".part");
}

void ProgramInstaller::start(const Source &source) {
    if (running())
        return;
    if (!source.available) {
        emit finished(false, QStringLiteral("There is no %1 build for this machine (%2)")
                                 .arg(source.name, QSysInfo::currentCpuArchitecture()));
        return;
    }
    m_source = source;
    m_failure = Failure::Unreached;
    begin();
    QDir().mkpath(QFileInfo(archivePart()).absolutePath());
    keepPace();
    m_fetchLater = paused();
    if (!m_fetchLater)
        fetchArchive(m_source.archive);
}

bool ProgramInstaller::cancel() {
    if (!running() || !(fetching() || m_fetchLater))
        return false;
    m_fetchLater = false;
    qInfo("[Arcade] %s's download stopped, as asked", qPrintable(what()));
    stopped();
    // Its request, and the one that takes its place where it asked for an
    // archive's rest in vain (arcadehttp::downloadToFile()).
    while (QNetworkReply *reply = fetching())
        reply->abort();
    removeLeftovers(m_source.target);
    emit finished(false, QString());
    return true;
}

void ProgramInstaller::fetchArchive(const QUrl &url) {
    // Given up on once nothing has come for a minute, and once it is bigger
    // than the archive can be. What came of one the network cut short stays,
    // for the next to go on with, and one that failed otherwise goes. Its
    // file that can't be written is said before this returns, and fails
    // again.
    m_failure = Failure::Lasting;
    QNetworkReply *reply = arcadehttp::downloadToFile(
        m_nam, url, archivePart(), kDownloadTimeoutMs,
        m_source.archiveMaxBytes > 0 ? m_source.archiveMaxBytes : kArchiveMaxBytes,
        m_source.name + QStringLiteral("'s archive"),
        this,
        [this](qint64 received, qint64 total) {
            // No further than the download's share, should a server send
            // more than it said.
            if (total > 0)
                setProgress(int(kDownloadDone * qMin(received, total) / total));
        },
        [this](const QString &error) {
            if (!running() || m_fetchLater)
                return;
            if (!error.isEmpty()) {
                fail(error);
                return;
            }
            m_failure = Failure::Lasting;
            setProgress(kDownloadDone);
            unpack();
        },
        // Its answer, before any of the archive: stopped there where the disk
        // hasn't the room for it, rather than filled by it, with nothing else
        // on it saved then either. What of it is there already goes then, and
        // counts as free.
        [this](qint64 size, qint64 here) {
            m_failure = Failure::CutShort;
            const qint64 free = freeSpace(QFileInfo(archivePart()).absolutePath());
            const qint64 needed = qint64(double(size) * m_source.room);
            if (size <= 0 || free < 0 || free + here >= needed)
                return QString();
            m_failure = Failure::Lasting;
            return noRoom(needed, free + here);
        });
    if (reply)
        m_failure = Failure::Unreached;
}

void ProgramInstaller::unpack() {
    // Off the GUI thread: hundreds of megabytes to write, and a block of
    // the archive held in memory meanwhile. Into a folder beside the one it
    // ends up as, then the folder the program came out in moved into place
    // (RetroArch's archive holds RetroArch-Win64, CPS-2 Recomp's CPS2Recomp;
    // MAME's has its files at the top, so the whole is moved, and CPS-2
    // Recomp's for macOS its app), over the one downloaded before, which
    // goes once it is, what of it is the user's (keep) carried over first.
    const QString part = archivePart();
    const QString staging = unpackFolder();
    const QString target = m_source.target;
    const QString program = m_source.program;
    const QString expected = m_source.sha256.toLower();
    const Format format = formatOf(m_source.archive.fileName());
    const QStringList keep = m_source.keep;
    const QStringList touch = m_source.touch;
    const bool packs = m_source.packs;
    const qint64 most = m_source.unpackedMaxBytes > 0 ? m_source.unpackedMaxBytes : kUnpackedMaxBytes;
    if (expected.isEmpty())
        qWarning("[Arcade] %s's download is not checked: no SHA-256 is known for %s",
                 qPrintable(m_source.name), qPrintable(m_source.archive.fileName()));
    m_watcher->setFuture(QtConcurrent::run(background::pool(),
                                           [part, staging, target, program, expected, format, keep, touch, packs, most,
                                            place = m_place, pace = m_pace](QPromise<QString> &promise) {
        background::quiet();
        promise.setProgressRange(0, 100);
        const auto cleanUp = [&] {
            QDir(staging).removeRecursively();
            QFile::remove(part);
        };
        // "" once it is in place, else why not; and for one in place, what
        // the user should know of it, where there is something (a second
        // result, Installer).
        const auto done = [&](const QString &error, const QString &notice = QString()) {
            cleanUp();
            promise.addResult(error);
            if (!notice.isEmpty())
                promise.addResult(notice);
        };
        // The file that was meant, before anything of it is read as an
        // archive: HTTPS alone says only where it came from.
        if (!expected.isEmpty()) {
            const QString actual = sha256Of(part, *pace);
            if (actual.isEmpty()) {
                done(QStringLiteral("The download could not be read to check it"));
                return;
            }
            if (actual != expected) {
                done(QStringLiteral("The download is not the file expected: its SHA-256 is %1, not %2")
                         .arg(actual, expected));
                return;
            }
        }
        QString error;
        const QStringList names = format == Format::TarGz ? targz::list(part, &error)
                                  : format == Format::Zip  ? zipfiles::list(part, &error)
                                                           : sevenzip::list(part, &error);
        if (!error.isEmpty()) {
            done(error);
            return;
        }
        // The program at the archive's top, or in a folder there.
        const QStringList wanted = program.split(QLatin1Char('/'));
        QString programDir;
        bool found = false;
        for (const QString &name : names) {
            const QString relative = sevenzip::safeRelativePath(name);
            if (name.endsWith(QLatin1Char('/')) || relative.isEmpty())
                continue;
            const QStringList parts = relative.split(QLatin1Char('/'));
            if (parts.size() != wanted.size() && parts.size() != wanted.size() + 1)
                continue;
            const QStringList tail = parts.mid(parts.size() - wanted.size());
            bool same = true;
            for (qsizetype i = 0; i < wanted.size() && same; ++i)
                same = tail.at(i).compare(wanted.at(i), Qt::CaseInsensitive) == 0;
            if (same) {
                programDir = parts.size() > wanted.size() ? parts.first() : QString();
                found = true;
                break;
            }
        }
        if (!found) {
            done(QStringLiteral("The download has no %1").arg(program));
            return;
        }
        QDir(staging).removeRecursively();
        const auto step = [&promise, &pace](qint64 written, qint64 total) {
            if (total > 0)
                promise.setProgressValue(kDownloadDone + int((100 - kDownloadDone) * written / total));
            return pace->go();
        };
        // The archive isn't read again. The games' programs packed as they
        // come out, where the disk would be short with them whole: their
        // archive's own size again, about.
        targz::Options options;
        options.consume = true;
        if (const qint64 size = format == Format::TarGz ? targz::unpackedSize(part) : 0; size > 0) {
            const qint64 free = freeSpace(QFileInfo(target).absolutePath());
            const bool pack = packs && free >= 0 && free < size + kRoomyBytes;
            const qint64 needed = !pack ? size : qint64(double(QFileInfo(part).size()) * (targz::consumes() ? 0.25 : 1.25));
            if (free >= 0 && free < needed) {
                done(noRoom(needed, free));
                return;
            }
            if (pack)
                options.pack = [launcher = wanted.last()](const QString &relative, qint64 bytes, bool executable) {
                    return executable && bytes >= recomp::kPackedLeastBytes
                           && relative.mid(relative.lastIndexOf(QLatin1Char('/')) + 1) != launcher;
                };
        }
        error = format == Format::TarGz ? targz::extract(part, staging, most, step, options)
                : format == Format::Zip  ? zipfiles::extract(part, staging, most, step)
                                         : sevenzip::extract(part, staging, most, kBlockMaxBytes, step);
        if (!error.isEmpty()) {
            done(error);
            return;
        }
        // On the disk before it goes over the one before.
        if (const QString why = syncTree(staging, *pace); !why.isEmpty()) {
            done(QStringLiteral("The download could not be written: ") + why);
            return;
        }
        // Not under a game that plays in the one before (hold()).
        if (!place->take()) {
            done(QStringLiteral("The app closed before it was in place"));
            return;
        }
        const auto placed = qScopeGuard([&place] { place->leave(); });
        // Into place: the one before set aside first, so that a failure
        // here leaves one or the other whole, and removed once the new one
        // is in.
        const QString from = programDir.isEmpty() ? staging : staging + QLatin1Char('/') + programDir;
        const QString before = target + QStringLiteral(".old");
        const bool replacing = QFileInfo::exists(target);
        // A folder an earlier download set aside and kept, as what of the
        // user's it held could not be moved out of it (below): what of that
        // the folder in place hasn't its own goes into it first, or nothing
        // is replaced, as the folder set aside goes before this one is. With
        // no folder in place (removed since), it is the one before, which
        // the user's things are moved out of once the new one is in.
        if (replacing && QFileInfo::exists(before)) {
            for (const QString &name : keep) {
                const QString was = before + QLatin1Char('/') + name;
                const QString now = target + QLatin1Char('/') + name;
                // Both have it as a folder (a game played since made the
                // user folder anew): what of the one set aside the one in
                // place hasn't goes into it, and nothing is replaced while
                // any of it is left.
                if (bothFolders(was, now) && !mergeInto(was, now)) {
                    done(QStringLiteral("%1 could not be moved from %2, which an earlier download kept, into %3:"
                                        " nothing is replaced while it is there")
                             .arg(name, before, target));
                    return;
                }
                if (QFileInfo::exists(was) && !QFileInfo::exists(now) && !QDir().rename(was, now)) {
                    done(QStringLiteral("%1 could not be moved from %2, which an earlier download kept, into %3:"
                                        " nothing is replaced while it is there")
                             .arg(name, before, target));
                    return;
                }
            }
        }
        if (replacing) {
            QDir(before).removeRecursively();
            if (!renameFolder(target, before)) {
                done(QStringLiteral("%1 could not be set aside for the new one").arg(target));
                return;
            }
        }
        if (!renameFolder(from, target)) {
            if (replacing)
                renameFolder(before, target);
            done(QStringLiteral("%1 could not be put in place").arg(target));
            return;
        }
        // The user's own from the one before, where the new one hasn't its
        // own: moved, not copied (a game's saves may be gigabytes of
        // recordings), and the one before kept where a move fails, which
        // the user is told of: the new one is in place without it.
        QStringList stayed;
        for (const QString &name : keep) {
            const QString was = before + QLatin1Char('/') + name;
            const QString now = target + QLatin1Char('/') + name;
            if (bothFolders(was, now) && !mergeInto(was, now)) {
                qWarning("[Arcade] %s could not be moved into the new %s: the one before is kept as %s",
                         qPrintable(name), qPrintable(target), qPrintable(before));
                stayed << name;
                continue;
            }
            if (QFileInfo::exists(was) && !QFileInfo::exists(now) && !QDir().rename(was, now)) {
                qWarning("[Arcade] %s could not be moved into the new %s: the one before is kept as %s",
                         qPrintable(name), qPrintable(target), qPrintable(before));
                stayed << name;
            }
        }
        for (const QString &name : touch) {
            QFile file(target + QLatin1Char('/') + name);
            if (!file.exists() && !file.open(QIODevice::WriteOnly))
                qWarning("[Arcade] %s could not be made: %s", qPrintable(file.fileName()), qPrintable(file.errorString()));
        }
        // The renames and moves on the disk too, before the one before goes.
        for (const QString &folder : { QFileInfo(target).absolutePath(), target }) {
            if (const QString why = syncPath(folder, true); !why.isEmpty())
                qWarning("[Arcade] %s could not be synced: %s", qPrintable(folder), qPrintable(why));
        }
        if (!stayed.isEmpty()) {
            done(QString(), QStringLiteral("The new version is in place, but %1 could not be moved into it: the folder"
                                           " before, with it, is kept as %2")
                                .arg(stayed.join(QStringLiteral(", ")), before));
            return;
        }
        QDir(before).removeRecursively();
        done(QString());
    }));
}

void ProgramInstaller::removeParts() {
    partial::sweep(archivePart());
    QDir(unpackFolder()).removeRecursively();
}
