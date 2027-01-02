#include "MpvController.h"
#include "VideoArgs.h"
#include <QThreadPool>
#include "EmbeddedMpv.h"
#include "../AppCore.h"
#include "../audio/AudioOutput.h"
#include "../util/YtDlpLocator.h"
#include "../util/MpvLocator.h"
#include "../util/AppImage.h"
#include "../util/ChildEnvironment.h"
#include "../util/DisplayHandoff.h"
#include "../util/FontconfigOverride.h"
#include "../util/AtomicFile.h"
#include "../util/RuntimeFiles.h"
#include "../audio/MenuMusic.h"
#include "../util/Board.h"
#include "../util/LegacyNames.h"
#include "../util/Diagnostics.h"
#include "../util/InstallHint.h"
#include "../util/RedactSecrets.h"
#include "../util/ServerTrust.h"
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImageReader>
#include <QScreen>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QDateTime>
#include <QRegularExpression>
#include <QDebug>
#include <QProcess>
#include <QHash>
#include <QMutex>
#include <algorithm>
#include <climits>
#include <cmath>
#include <iterator>

namespace {

// A process retired for the next session (loadAndPlay) is told to quit, is
// killed if it is still there a second later, and is given up on
// (screenBusy) if even that hasn't ended it a few seconds on. One the user
// stopped (stop(), back) is asked to quit over its control connection first,
// and has this long to act on it before it is terminated the same way.
constexpr int kRetireKillMs   = 1000;
constexpr int kRetireGiveUpMs = 5000;
constexpr int kQuitGraceMs    = 1500;
// Commands kept for the player's control connection to come (sendCommand()).
constexpr int kMostCommandsWaiting = 32;
// A key held down in mpv for its repeats (sendKey()) is let go when no
// repeat has come for this long: a keyboard's repeats come every few dozen
// milliseconds, a pad's every 100 ms, so a release that went astray (the
// view lost its focus meanwhile) can't leave a key down for good.
constexpr int kHeldKeyMs = 400;
// How mpv repeats a key held down (the --input-ar-* options every session
// gets): after a moment, six times a second, each repeat run as the player
// gets to it and no faster, and none once the key is up. A TV remote's
// volume key takes the range in three seconds or so at that rate, and a
// held ◄ ► scans at a minute a second.
constexpr int kMpvRepeatDelayMs = 150;
constexpr int kMpvRepeatsPerSecond = 6;
// How long a session's mpv has to open what it plays, and from there to
// its first picture, before it is taken for one that never will
// (startTimedOut()): a file in a second or two on a Pi, a disc that has to
// spin up in ten; a server's stream gets longer for both. OSDOS_START_TIMEOUT_MS
// stands in for all four in tests.
constexpr int kOpenLocalMs    = 25000;
constexpr int kOpenRemoteMs   = 90000;
constexpr int kPictureLocalMs = 10000;
constexpr int kPictureRemoteMs = 45000;
// Back before a session's first picture, this long after its mpv started,
// is worth what the mpv was doing in the log.
constexpr int kLeftEarlyMs = 4000;
// loadAndPlay() starts its session this long later, so that its player's
// loading screen is drawn first (see play()), as relaunch() starts one again;
// from there it looks this often for the screen to be free
// (whenScreenFree()).
constexpr int kLaunchTickMs = 50;
constexpr int kScreenPollMs = 25;
// The player's control connection is tried this often until it is made
// (MpvSocket::connectTo()). One lost, and not made again this long later while the
// player still plays, is worth a line in the log.
constexpr int kConnectRetryMs = 100;
constexpr int kReconnectNoteMs = 3000;
// The watchdog looks this often for a session that has said nothing of its
// position for the second while it plays: a possible freeze, for the log.
constexpr int kWatchdogTickMs = 10000;
constexpr int kWatchdogSilenceMs = 30000;
// mpv tells the position at every frame (24 to 60 times a second); the views
// hear it at most this often (reportPosition()), at once where it must be
// exact.
constexpr int kPositionReportMs = 250;
// Loaded with a --start, in the app's folder: only the first video asked for
// starts there, also when it ends before it plays.
const char kStartOnceScript[] = "/scripts/mpv-start-once.lua";
// The key bindings every session's mpv gets, a process's and an embedded
// session's alike (--input-conf). Back ends the video (backFromProcess), and
// opens its player's menu if it has one; with Transparent Background it
// returns to the menus and leaves the video playing (detachToMenus). Which is
// decided here, not in mpv: one file for both. The deck's own menu still
// takes back first while it is open (its bindings are forced).
const char kInputConf[] = "ESC script-message osdos-menu\n"
                          "BS script-message osdos-menu\n"
                          "ENTER cycle pause\n";

// Whether the file at `path` holds `text`, whole: left as it is when it does
// (an mpv just started may be reading it), written when it doesn't or isn't
// there (the first session's, or a cleaner took it since the last). False,
// with the reason in the log, when it couldn't be written: mpv is then given
// no file, rather than the name of one that isn't the app's.
bool holdsOrWritten(const QString &path, const QByteArray &text) {
    if (path.isEmpty())
        return false;
    QFile there(path);
    if (there.open(QIODevice::ReadOnly) && there.readAll() == text)
        return true;
    there.close();
    return writeFileAnew(path, text, QFile::ReadOwner | QFile::WriteOwner);
}

// Whether a player's own mpv options (its extraArgs) say what becomes of
// yt-dlp's hook, which is off otherwise (trackArgs()).
bool asksForYtdl(const QStringList &extraArgs) {
    return std::any_of(extraArgs.cbegin(), extraArgs.cend(), [](const QString &a) {
        return a == QLatin1String("--ytdl") || a.startsWith(QLatin1String("--ytdl="));
    });
}

// Whether the log would blank some of it (redactSecrets()): a media server's
// token, the sign-in of an address.
bool holdsSecret(const QString &text) {
    return redactSecrets(text) != text;
}

// An address mpv takes from a playlist as it takes one from its command line
// (anything else is "potentially unsafe" there, and refused).
bool webAddress(const QString &word) {
    return word.startsWith(QLatin1String("http://"), Qt::CaseInsensitive)
           || word.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
}

// An option as a line of an mpv config file, its value quoted by its length
// in bytes ("%5%value"): mpv then takes it as it is, a header's own quotes, a
// "#" and a "," with it, where its other ways of quoting end at one of them.
QByteArray configLine(const char *option, const QString &value) {
    const QByteArray bytes = value.toUtf8();
    return QByteArray(option) + "=%" + QByteArray::number(bytes.size()) + '%' + bytes + '\n';
}

// What an mpv binary's own list of options (--list-options) says that its
// command line depends on. `forcedSubtitles`: whether it takes "forced" for
// --subs-with-matching-audio, which came with mpv 0.38; an older one refuses
// the whole command line for it ("option parameter could not be parsed"),
// and the video never starts (a Flag before, Choices with "forced" since).
// `loadOptions`: which of kLoadOptions it lists, each an option that keeps
// one of mpv's own Lua scripts from loading (unusedScriptsOff()).
struct MpvTraits {
    bool forcedSubtitles = true;
    QStringList loadOptions;
};

// mpv's own scripts that a session without a keyboard or mouse of mpv's own
// has no use for: the statistics page (`i`), the console (`` ` ``) and, in
// newer mpv, its menus (select), its pan and zoom by mouse (positioning) and
// its command list (commands). Each is reached only by a key or a click
// that goes to mpv itself; none by OSD/OS's own scripts, key bindings or
// commands. The console's option was load-osd-console before mpv 0.39.
// auto_profiles isn't among them: it applies a profile-cond in the user's
// mpv.conf, which the process reads.
const char *const kLoadOptions[] = { "load-stats-overlay", "load-console", "load-osd-console",
                                     "load-select", "load-positioning", "load-commands" };

// Its stamp: the binary's path, size and time. Another mpv, or this one
// updated, is asked anew. The AppImage's own mpv by the image and its place
// in it (appimage::stablePath()): the image is mounted at a new path each
// run, and its mpv would be asked anew at every start.
struct MpvStamp {
    QString path;
    qint64 size = -1;
    qint64 modified = 0;
    bool operator==(const MpvStamp &other) const {
        return path == other.path && size == other.size && modified == other.modified;
    }
    QString key() const {
        return path + QLatin1Char('|') + QString::number(size) + QLatin1Char('|') + QString::number(modified);
    }
};

MpvStamp stampOf(const QString &bin) {
    const QFileInfo info(bin);
    return { appimage::stablePath(info.absoluteFilePath()), info.size(), info.lastModified().toMSecsSinceEpoch() };
}

// The answer kept in the data folder from one run to the next, for the last
// mpv asked: {"version", "mpv", "size", "modified", "forcedSubtitles",
// "loadOptions"}. One of another version or stamp, or that can't be read,
// counts for none.
constexpr int kTraitsVersion = 2;

QString traitsFile(const QString &dataRoot) {
    return dataRoot.isEmpty() ? QString() : dataRoot + QStringLiteral("/mpv-options.json");
}

bool readTraits(const QString &file, const MpvStamp &stamp, MpvTraits *traits) {
    QFile f(file);
    if (file.isEmpty() || !f.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.value(QLatin1String("version")).toInt() != kTraitsVersion
        || !(MpvStamp{ o.value(QLatin1String("mpv")).toString(),
                       qint64(o.value(QLatin1String("size")).toDouble(-1)),
                       qint64(o.value(QLatin1String("modified")).toDouble()) } == stamp)
        || !o.value(QLatin1String("forcedSubtitles")).isBool()
        || !o.value(QLatin1String("loadOptions")).isArray())
        return false;
    traits->forcedSubtitles = o.value(QLatin1String("forcedSubtitles")).toBool();
    traits->loadOptions.clear();
    for (const QJsonValue &name : o.value(QLatin1String("loadOptions")).toArray()) {
        // Only those this build knows: the file is never a way to put
        // anything else on mpv's command line.
        const QString option = name.toString();
        if (std::any_of(std::begin(kLoadOptions), std::end(kLoadOptions),
                        [&option](const char *known) { return option == QLatin1String(known); }))
            traits->loadOptions << option;
    }
    return true;
}

void writeTraits(const QString &file, const MpvStamp &stamp, const MpvTraits &traits) {
    if (file.isEmpty())
        return;
    const QJsonObject o{ { QStringLiteral("version"), kTraitsVersion },
                         { QStringLiteral("mpv"), stamp.path },
                         { QStringLiteral("size"), double(stamp.size) },
                         { QStringLiteral("modified"), double(stamp.modified) },
                         { QStringLiteral("forcedSubtitles"), traits.forcedSubtitles },
                         { QStringLiteral("loadOptions"), QJsonArray::fromStringList(traits.loadOptions) } };
    writeFileAtomically(file, QJsonDocument(o).toJson(QJsonDocument::Compact));
}

void logTraits(const QString &bin, const MpvTraits &traits) {
    if (!traits.forcedSubtitles)
        qInfo("[MpvController] %s is older than mpv 0.38 (no \"forced\" for --subs-with-matching-audio): "
              "Forced Only subtitles go by --subs-fallback-forced=always alone", qPrintable(bin));
}

// The answers of this run, by stamp.
QMutex g_traitsMutex;
QHash<QString, MpvTraits> g_traits;

// What the mpv at `bin` is known to say, from this run or the data folder's
// file, without asking it; false if neither has it.
bool knownTraits(const QString &bin, const QString &dataRoot, MpvTraits *traits) {
    const MpvStamp stamp = stampOf(bin);
    {
        const QMutexLocker locker(&g_traitsMutex);
        const auto found = g_traits.constFind(stamp.key());
        if (found != g_traits.constEnd()) {
            *traits = *found;
            return true;
        }
    }
    if (!readTraits(traitsFile(dataRoot), stamp, traits))
        return false;
    logTraits(bin, *traits);
    const QMutexLocker locker(&g_traitsMutex);
    g_traits.insert(stamp.key(), *traits);
    return true;
}

// What the mpv at `bin` says, asked once for each binary: ahead of need off
// the app's thread (MpvController::warmUp()), or here on its first video
// that needs it, which then waits for an ask already under way rather than
// starting another. Kept in the data folder for the runs after. One that
// can't be asked is taken to say yes to all, and is asked again next run.
MpvTraits mpvTraits(const QString &bin, const QString &dataRoot) {
    MpvTraits traits;
    if (bin.isEmpty() || knownTraits(bin, dataRoot, &traits))
        return traits;
    static QMutex asking;
    const QMutexLocker one(&asking);
    if (knownTraits(bin, dataRoot, &traits))
        return traits;
    const MpvStamp stamp = stampOf(bin);
    QProcess ask;
    ask.setProcessChannelMode(QProcess::MergedChannels);
    ask.setProcessEnvironment(childenv::forProgram(bin));
    ask.start(bin, { QStringLiteral("--no-config"), QStringLiteral("--list-options") });
    const bool answered = ask.waitForStarted(2000) && ask.waitForFinished(5000)
                          && ask.exitStatus() == QProcess::NormalExit;
    if (answered) {
        QList<QByteArray> listed;
        for (const QByteArray &line : ask.readAll().split('\n')) {
            const QByteArray option = line.trimmed();
            if (option.startsWith("--subs-with-matching-audio "))
                traits.forcedSubtitles = option.contains("forced");
            if (option.startsWith("--load-"))
                listed << option.mid(2, option.indexOf(' ') - 2);
        }
        for (const char *name : kLoadOptions) {
            if (listed.contains(QByteArray(name)))
                traits.loadOptions << QLatin1String(name);
        }
    } else {
        ask.kill();
        ask.waitForFinished(1000);
    }
    logTraits(bin, traits);
    {
        const QMutexLocker locker(&g_traitsMutex);
        g_traits.insert(stamp.key(), traits);
    }
    // On the disk off the app's thread: the file is synced to the card.
    if (answered) {
        const QString file = traitsFile(dataRoot);
        QThreadPool::globalInstance()->start([file, stamp, traits] { writeTraits(file, stamp, traits); });
    }
    return traits;
}

// The options that keep mpv's own scripts a session has no use for from
// loading (kLoadOptions), as many as this mpv lists: an option it doesn't
// know would stop it from starting. The console's by its newer name where
// both are listed.
QStringList unusedScriptsOff(const MpvTraits &traits) {
    QStringList args;
    for (const QString &name : traits.loadOptions) {
        if (name == QLatin1String("load-osd-console") && traits.loadOptions.contains(QStringLiteral("load-console")))
            continue;
        args << QStringLiteral("--") + name + QStringLiteral("=no");
    }
    return args;
}

// The last value an option was given among these, "" if none.
QString lastOption(const QStringList &options, const QLatin1String &name) {
    QString value;
    const QString prefix = QStringLiteral("--") + name + QLatin1Char('=');
    for (const QString &option : options) {
        if (option == QLatin1String("--"))
            break;
        if (option.startsWith(prefix))
            value = option.mid(prefix.size());
    }
    return value;
}

// Whether these options leave mpv a hardware decoder to try: the last
// --hwdec among them, other than "no".
bool asksHardwareDecode(const QStringList &options) {
    const QString hwdec = lastOption(options, QLatin1String("hwdec"));
    return !hwdec.isEmpty() && hwdec != QLatin1String("no");
}

// The end of the log mpv keeps of a session (--log-file): its last lines
// since `stamp` (the line loadAndPlay() puts in the file as the session
// starts, and the one after it), mpv's chatter aside (a script's every key
// binding, its own options), long ones cut short.
QStringList logEnd(const QString &path, const QLatin1String &stamp, int most) {
    constexpr qint64 kRead = 65536;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const qint64 size = file.size();
    file.seek(qMax<qint64>(0, size - kRead));
    QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    if (size > kRead && !lines.isEmpty())
        lines.removeFirst();
    for (int i = int(lines.size()) - 1; i >= 0; --i) {
        if (lines.at(i).startsWith(stamp)) {
            lines = lines.mid(i + 2);
            break;
        }
    }
    // Its options one by one, each session's the same, go too.
    static const QRegularExpression kDebug(QStringLiteral("^\\[[ 0-9.]+\\]\\[([dt]\\]|v\\]\\[cplayer\\] Setting option )"));
    lines.erase(std::remove_if(lines.begin(), lines.end(), [](const QString &line) { return line.contains(kDebug); }),
                lines.end());
    lines = lines.mid(qMax(0, int(lines.size()) - most));
    for (QString &line : lines)
        line.truncate(300);
    return lines;
}

// kill() for a process still running delayMs on. Timed on the process
// itself, so one gone and deleted meanwhile is left alone.
void killUnlessGone(QProcess *process, int delayMs) {
    QPointer<QProcess> proc(process);
    QTimer::singleShot(delayMs, process, [proc]() {
        if (!proc || proc->state() == QProcess::NotRunning)
            return;
        qWarning("[MpvController] mpv (pid %lld) is still there after SIGTERM; killing it",
                 qint64(proc->processId()));
        proc->kill();
    });
}

// terminate() for a process still running delayMs after it was asked to
// quit, and kill() kRetireKillMs after that: an mpv that reads neither its
// quit nor the signal (stuck in a driver's call, or on a mount gone away)
// goes all the same, and the screen with it.
void terminateUnlessGone(QProcess *process, int delayMs) {
    QPointer<QProcess> proc(process);
    QTimer::singleShot(delayMs, process, [proc, delayMs]() {
        if (!proc || proc->state() == QProcess::NotRunning)
            return;
        qWarning("[MpvController] mpv (pid %lld) hasn't quit %d ms after it was asked to; terminating it",
                 qint64(proc->processId()), delayMs);
        proc->terminate();
        killUnlessGone(proc, kRetireKillMs);
    });
}

// A channel logo of the user's own (Settings → TV / Movie → Logo Image), read
// for mpv-logo.lua to lay over the picture with mpv's overlay-add: at the
// height OSD/OS's logo stands (7% of the output's, `outputHeight` pixels), its
// shape kept on pixels `pixelAspect` as wide as they are tall (a tube's aren't
// square), as raw premultiplied BGRA, mpv's overlay format, in `out`. mpv
// before 0.38 can't scale an overlay, so it is made at the size it is shown.
// False, and a line in the log, for a picture that can't be read.
bool writeLogoOverlay(const QString &image, const QString &out, int outputHeight, double pixelAspect,
                      int *width, int *height) {
    QImageReader reader(image);
    reader.setAutoTransform(true);
    // A camera's picture may be stored on its side and turned as it is read,
    // after it is scaled: its size as stored, and the size it is scaled to,
    // are turned too.
    const bool turned = reader.transformation() & QImageIOHandler::TransformationRotate90;
    const QSize natural = turned ? reader.size().transposed() : reader.size();
    const int h = qMax(8, qRound(outputHeight * 0.07));
    const auto widthFor = [h, pixelAspect](const QSize &size) {
        return qMax(1, qRound(double(size.width()) * h / size.height() / pixelAspect));
    };
    if (natural.isValid() && !natural.isEmpty()) {
        const QSize shown(widthFor(natural), h);
        reader.setScaledSize(turned ? shown.transposed() : shown);
    }
    QImage picture = reader.read();
    if (picture.isNull()) {
        qWarning("[MpvController] logo image %s: %s", qPrintable(image), qPrintable(reader.errorString()));
        return false;
    }
    if (picture.height() != h)
        picture = picture.scaled(widthFor(picture.size()), h, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    picture = picture.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QByteArray raw;
    raw.reserve(picture.width() * picture.height() * 4);
    for (int y = 0; y < picture.height(); ++y)
        raw.append(reinterpret_cast<const char *>(picture.constScanLine(y)), picture.width() * 4);
    // Replaced whole, not rewritten in place: an mpv started just before (one
    // being retired, or libmpv inside the app) may still be reading the last.
    if (!writeFileAtomically(out, raw))
        return false;
    *width = picture.width();
    *height = picture.height();
    return true;
}

// Whether the user gives mpv the screen's shape themselves (monitoraspect or
// monitorpixelaspect, tuned against a test pattern for a tube whose picture
// isn't quite 4:3), in the mpv_video_args setting (`videoArgs`) or mpv.conf:
// then theirs stands, in place of a tube's 4:3. mpv reads $MPV_HOME, else
// $XDG_CONFIG_HOME/mpv (~/.config/mpv while that is unset or empty), and
// /etc/mpv. A line under a [profile] counts too: the profile may be in use
// (profile=, profile-cond), and the 4:3 on the command line would win over
// it.
bool userSetsScreenShape(const QString &videoArgs) {
    static const QRegularExpression key(QStringLiteral("^(--)?monitor(pixel)?aspect\\s*="));
    const QStringList args = videoArgs.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (std::any_of(args.cbegin(), args.cend(), [](const QString &a) { return key.match(a).hasMatch(); }))
        return true;
    const QString home = qEnvironmentVariable("MPV_HOME");
    QString config = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (config.isEmpty())
        config = QDir::homePath() + QStringLiteral("/.config");
    for (const QString &path : { home.isEmpty() ? config + QStringLiteral("/mpv/mpv.conf")
                                                : home + QStringLiteral("/mpv.conf"),
                                 QStringLiteral("/etc/mpv/mpv.conf") }) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        if (std::any_of(lines.cbegin(), lines.cend(), [](const QString &line) { return key.match(line.trimmed()).hasMatch(); }))
            return true;
    }
    return false;
}

// mpv's terminal output without its status line, the "AV: 00:12:34 / ..."
// (or "A:", "V:", "(Paused) AV:") it prints a few times a second while it
// plays, which says nothing the control connection doesn't, and trimmed.
QString withoutStatusLines(const QString &text) {
    QStringList kept;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty())
            continue;
        const QString status = line.startsWith(QLatin1String("(Paused) ")) ? line.mid(9) : line;
        if (status.startsWith(QLatin1String("AV: ")) || status.startsWith(QLatin1String("A: "))
                || status.startsWith(QLatin1String("V: ")))
            continue;
        kept << line;
    }
    return kept.join(QLatin1Char('\n'));
}

// mpv's line on what went wrong, among its output: the first that says an
// error or a failure, past the decoders' complaints about a damaged frame,
// which a video plays on through, mpv's "Exiting... (Errors when loading
// file)", which says nothing of why, and the dynamic loader's word on a
// library LD_PRELOAD names that it couldn't load ("ERROR: ld.so: object …
// cannot be preloaded …: ignored."): the process starts without it, and
// under Steam that line came first at every video, in place of mpv's own.
// Cut short for a notice, so it is given the output with its secrets out
// already (redactSecrets()): one cut in two would no longer be known for one.
QString firstErrorLine(const QString &text) {
    static const QRegularExpression kError(QStringLiteral("\\b(error|failed|cannot|unable)\\b"),
                                           QRegularExpression::CaseInsensitiveOption);
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.startsWith(QLatin1String("Exiting...")) || line.startsWith(QLatin1String("[ffmpeg/video]"))
                || line.startsWith(QLatin1String("[ffmpeg/audio]")) || line.startsWith(QLatin1String("[vd]"))
                || line.startsWith(QLatin1String("[ad]")) || line.startsWith(QLatin1String("ERROR: ld.so:"))
                || !kError.match(line).hasMatch())
            continue;
        return line.size() > 160 ? line.left(159) + QChar(0x2026) : line;
    }
    return {};
}

// Text for the log with every address in it cut down to where it leads, its
// scheme and host: the rest of one may name a user, a password or a token
// that redactSecrets() has no pattern for (a card's own stream, a server
// yet to come).
QString hostsOnly(QString text) {
    static const QRegularExpression kAddress(
        QStringLiteral("\\b([a-z][a-z0-9+.-]*://)(?:[^/\\s?#@]*@)?([^/\\s?#]+)\\S*"),
        QRegularExpression::CaseInsensitiveOption);
    text.replace(kAddress, QStringLiteral("\\1\\2"));
    return text;
}

} // namespace

MpvController::MpvController(const QString &appRoot, const QString &dataRoot,
                             AppCore *appCore, DisplayHandoff *handoff,
                             QObject *parent)
    : QObject(parent)
    , m_appCore(appCore)
    , m_handoff(handoff)
    , m_appRoot(appRoot)
    , m_dataRoot(dataRoot)
#ifdef Q_OS_WIN
    // mpv's control connection on Windows is a named pipe, which QLocalSocket
    // opens by the same name.
    , m_socketPath(QStringLiteral("\\\\.\\pipe\\osdos-mpv-") + QString::number(QCoreApplication::applicationPid()))
#endif
{
    placeRunFiles();
    // What a run that ended badly left of its last process's (offCommandLine()).
    QFile::remove(m_privateOptionsPath);
    QFile::remove(m_privateMediaPath);
    m_videoProfile = detectVideoProfile();
    qInfo("[MpvController] video profile: %s",
          m_videoProfile == VideoProfile::Pi4       ? "Pi 4 — drm + drm-copy,v4l2m2m-copy"
        : m_videoProfile == VideoProfile::Pi3       ? "Pi 3 — gpu/drm + v4l2m2m (zero-copy)"
        : m_videoProfile == VideoProfile::PiFullKms ? "Pi 5 (Full KMS) — drm + auto-safe"
                                                    : "generic");

    // A video played inside the window ends when anything else takes the
    // screen (a takeover script, a web player, a game): left playing behind
    // the menus, or full screen still, whose player is told (endEmbedded());
    // and when the setting is turned off.
    if (m_handoff) {
        connect(m_handoff, &DisplayHandoff::handingOff, this, [this](const QString &owner) {
            if (owner != QLatin1String(kHandoffOwner) && m_embedded && m_embedded->running())
                endEmbedded();
        });
    }
    if (m_appCore) {
        connect(m_appCore, &AppCore::appSettingChanged, this, [this](const QString &key, const QString &) {
            if (key == QLatin1String("transparent_background") && !transparentBackground())
                stopBackground();
            else
                followVideoSetting(key);
        });
    }

    m_hasMpvOscScript     = QFile::exists(m_appRoot + "/scripts/mpv-osc.lua");
    m_hasAmbientOscScript = QFile::exists(m_appRoot + "/scripts/mpv-osc-ambient.lua");
    m_hasMediaKeysScript  = QFile::exists(m_appRoot + "/scripts/mpv-media-keys.lua");

    m_ipc = new MpvSocket(this, kConnectRetryMs);
    connect(m_ipc, &QLocalSocket::connected, this, [this] {
        if (m_reconnecting) {
            m_reconnecting = false;
            qWarning("[MpvController] Control connection to the player made again");
        }
        m_lastIpcEventMs = QDateTime::currentMSecsSinceEpoch();
        m_watchdogTimer->start();
        sendCommand({"observe_property", 1, "time-pos"});
        sendCommand({"observe_property", 2, "duration"});
        sendCommand({"observe_property", 3, "playlist-pos"});
        sendCommand({"observe_property", 4, "pause"});
        // Whether it plays yet: the end of the start's watch (watchStart()).
        sendCommand({"observe_property", 5, "core-idle"});
        // What was asked before the connection came, in its order: a key's
        // keydown and keyup among it (sendKey()), so a key held down across a
        // break is let go as it was.
        const QList<QJsonArray> waiting = std::exchange(m_commandsWaiting, {});
        for (const QJsonArray &command : waiting)
            sendCommand(command);
    });

    // A key held down in mpv (sendKey()) let go when its repeats stop coming.
    m_keyUpTimer = new QTimer(this);
    m_keyUpTimer->setSingleShot(true);
    m_keyUpTimer->setInterval(kHeldKeyMs);
    connect(m_keyUpTimer, &QTimer::timeout, this, &MpvController::releaseKeys);
    connect(m_ipc, &QLocalSocket::readyRead, this, &MpvController::onIpcReadyRead);

    // The player's control connection gone while it is wanted: made again.
    // An mpv ending closes it too, a moment before its process has gone, so
    // that alone isn't worth a line in the log; one that still plays a few
    // seconds on without it is.
    connect(m_ipc, &QLocalSocket::disconnected, this, [this]() {
        if (!m_ipcWanted) return;
        m_reconnecting = true;
        m_watchdogTimer->stop();
        m_ipc->connectTo(m_socketPath);
        const int serial = m_launchSerial;
        QTimer::singleShot(kReconnectNoteMs, this, [this, serial]() {
            if (m_reconnecting && serial == m_launchSerial
                    && ((m_process && m_process->state() == QProcess::Running) || videoActive()))
                qWarning("[MpvController] Control connection to the playing player lost; making it again");
        });
    });

    // The watchdog is exempt while paused: time-pos is legitimately silent then
    // (a long pause is a normal state, the screen saver running over it), and
    // the unpause property-change event refreshes m_lastIpcEventMs so the 30 s
    // window restarts fresh on resume.
    m_watchdogTimer = new QTimer(this);
    m_watchdogTimer->setInterval(kWatchdogTickMs);
    connect(m_watchdogTimer, &QTimer::timeout, this, [this] {
        if (m_ipc->state() != QLocalSocket::ConnectedState || m_paused) return;
        qint64 silenceMs = QDateTime::currentMSecsSinceEpoch() - m_lastIpcEventMs;
        if (silenceMs > kWatchdogSilenceMs) {
            qWarning("[MpvController] WATCHDOG: no IPC time-pos event for %lld s — possible freeze",
                     silenceMs / 1000);
        }
    });

    m_startTimer = new QTimer(this);
    m_startTimer->setSingleShot(true);
    connect(m_startTimer, &QTimer::timeout, this, &MpvController::startTimedOut);

    m_positionTimer = new QTimer(this);
    m_positionTimer->setSingleShot(true);
    connect(m_positionTimer, &QTimer::timeout, this, &MpvController::flushPosition);
}

MpvController::~MpvController() {
    m_ipcWanted = false;
    // An embedded session ends first, while everything it reports to is still here.
    if (m_embedded)
        m_embedded->stop();
    // Shutdown may occur while a replacement is waiting for the old player.
    // Both processes must release the display before the handoff is restored.
    for (QProcess *process : {m_process, m_retiringProcess.data()}) {
        if (process && process->state() != QProcess::NotRunning) {
            process->disconnect();
            process->terminate();
            if (!process->waitForFinished(2000)) {
                process->kill();
                process->waitForFinished(1000);
            }
        }
    }
    QFile::remove(m_privateOptionsPath);
    QFile::remove(m_privateMediaPath);
    // Quitting mid-playback on a headless Pi would leave the VT switched away
    // and DRM master dropped — a black screen or a stray text console. Restore
    // synchronously here: terminate() above has already released mpv's hold on
    // the device, and we're exiting, so there's no point deferring 200 ms.
    // A no-op if mpv wasn't holding the screen (any platform, any mode).
    if (m_handoff)
        m_handoff->releaseNow(QLatin1String(kHandoffOwner));
}

// Where a session's files go: a folder of the user's own, not the temp folder
// every account writes in (util/RuntimeFiles.h). Asked as the app starts and
// for each session: the folder may have been taken away since the last, and
// is made again then. A path is "" where there is no such folder, and its
// file is then left out of what mpv is given.
void MpvController::placeRunFiles() {
#ifndef Q_OS_WIN
    m_socketPath = runtimefiles::path(QStringLiteral("osdos-mpv.sock"));
#endif
    m_inputConfPath = runtimefiles::path(QStringLiteral("osdos-input.conf"));
    m_logFilePath = runtimefiles::path(QStringLiteral("osdos-mpv.log"));
    m_subInfoPath = runtimefiles::path(QStringLiteral("osdos-mpv-subinfo.json"));
    m_privateOptionsPath = runtimefiles::path(QStringLiteral("osdos-mpv-private.conf"));
    m_privateMediaPath = runtimefiles::path(QStringLiteral("osdos-mpv-private.m3u"));
    m_logoOverlayPath = runtimefiles::path(QStringLiteral("osdos-logo.bgra"));
}

QStringList MpvController::sessionArgs(const PlaybackRequest &request, bool embedded) {
    QStringList args = scriptArgs(request, embedded);
    args << trackArgs(request, embedded) << presentationArgs(embedded);
    return args;
}

QStringList MpvController::scriptArgs(const PlaybackRequest &request, bool embedded) {
    // The Pi 3 overlay plane can't crop; a picture drawn inside the app can.
    const bool noCrop = !embedded && cropUnavailable();
    const bool ambient = request.oscMode == QLatin1String("ambient");
    const bool hasOscScript = ambient ? m_hasAmbientOscScript : m_hasMpvOscScript;
    const QString oscScript = m_appRoot + "/scripts/" + (ambient ? "mpv-osc-ambient.lua" : "mpv-osc.lua");

    QStringList args;
    if (!m_socketPath.isEmpty())
        args << QString("--input-ipc-server=%1").arg(m_socketPath);
    if (!m_logFilePath.isEmpty())
        args << QString("--log-file=%1").arg(m_logFilePath);
    args << (hasOscScript ? "--osc=no" : "--osc=yes")
         << "--osd-level=0";
    args << osdFontArgs();

    if (hasOscScript)
        args << QString("--script=%1").arg(oscScript);

    // Media-key handling + themed volume bar — loaded for every mode so HID
    // media keys work anytime mpv is playing, not just inside a given module.
    if (m_hasMediaKeysScript)
        args << QString("--script=%1").arg(m_appRoot + "/scripts/mpv-media-keys.lua");

    // Screen saver Lua script — loaded while the screensaver_timeout setting
    // is a positive number of seconds, five minutes when never saved ("OFF"
    // parses to 0 and disables). The timeout reaches the script via scriptOpts below.
    int screensaverTimeout = 0;
    if (m_appCore) {
        // Never saved: five minutes, as Settings → Screen → Screen Saver has it.
        const QString saved = m_appCore->get_setting(QString(), "screensaver_timeout").toString();
        const int n = saved.isEmpty() ? 300 : saved.toInt();
        const QString ssScript = m_appRoot + "/scripts/mpv-screensaver.lua";
        if (n > 0 && QFile::exists(ssScript)) {
            screensaverTimeout = n;
            args << QString("--script=%1").arg(ssScript);
        }
    }

    // Settings' CHANNEL LOGO (channelLogo()): its corner and picture reach
    // the script with the script options below.
    const ChannelLogo logo = channelLogo(embedded);
    if (!logo.corner.isEmpty())
        args << QString("--script=%1").arg(m_appRoot + "/scripts/mpv-logo.lua");

    // Still-image playback only: the script that has mpv's KMS output repaint
    // for each still of a photo playlist (it says why). Video playback is
    // untouched.
    if (request.imageContent) {
        const QString slideshowScript = m_appRoot + "/scripts/mpv-slideshow-redraw.lua";
        if (QFile::exists(slideshowScript))
            args << QString("--script=%1").arg(slideshowScript);
    }

    // The scripts' options, all in the one --script-opts below: a second
    // would replace, not append to, the first.
    QStringList scriptOpts;
    if (request.transcodeOffsetSec > 0.5f)
        scriptOpts << QString("transcode-offset=%1").arg(double(request.transcodeOffsetSec), 0, 'f', 3);
    if (screensaverTimeout > 0)
        scriptOpts << QString("screensaver_timeout=%1").arg(screensaverTimeout);
    if (!logo.corner.isEmpty())
        scriptOpts << QString("logo-corner=%1").arg(logo.corner);
    if (logo.width > 0)
        scriptOpts << QString("logo-image=%1").arg(m_logoOverlayPath)
                   << QString("logo-width=%1").arg(logo.width) << QString("logo-height=%1").arg(logo.height);
    // Tell the OSC scripts to hide their CROP button on decode paths where
    // --panscan would blank the video (Pi 3 overlay path, 1080p Playback ON).
    if (noCrop)
        scriptOpts << QStringLiteral("hide-crop=1");

    // Hand the OSC a map of external sub-file URL -> friendly track name so it can show
    // the real subtitle name. mpv otherwise titles an external sub from its URL basename
    // (e.g. "Stream.srt" for Jellyfin sidecars). Purely cosmetic — it does not affect
    // which sub mpv loads or selects.
    QFile::remove(m_subInfoPath);
    const QStringList &subFiles = request.subFiles;
    const QStringList &subTitles = request.subTitles;
    if (!subTitles.isEmpty() && subTitles.size() == subFiles.size()) {
        QJsonObject info;
        for (int i = 0; i < subFiles.size(); ++i) {
            if (!subTitles[i].isEmpty())
                info.insert(subFiles[i], subTitles[i]);
        }
        // Named to the script only once it is written whole. Path is comma-
        // and space-free, so it is safe in the script-opts list.
        if (!info.isEmpty() && !m_subInfoPath.isEmpty()
                && writeFileAnew(m_subInfoPath, QJsonDocument(info).toJson(QJsonDocument::Compact),
                                 QFile::ReadOwner | QFile::WriteOwner))
            scriptOpts << QString("subinfo-file=%1").arg(m_subInfoPath);
    }
    // Point mpv's ytdl_hook at the same user-updatable yt-dlp the app resolves,
    // so both agree on one copy even when it isn't on the global PATH (the
    // SteamOS story). The comma guard mirrors the subinfo-file constraint (a path with a comma
    // would break the join); realistically never hit.
    if (asksForYtdl(request.extraArgs)) {
        const QString ytdlPath = ytdlp::locate(m_dataRoot);
        if (!ytdlPath.isEmpty() && !ytdlPath.contains(QLatin1Char(',')))
            scriptOpts << QString("ytdl_hook-ytdl_path=%1").arg(ytdlPath);
    }
    if (!scriptOpts.isEmpty())
        args << QString("--script-opts=%1").arg(scriptOpts.join(QStringLiteral(",")));
    return args;
}

MpvController::ChannelLogo MpvController::channelLogo(bool embedded) {
    // Settings' CHANNEL LOGO: OSD/OS's logo in a corner of the picture, drawn
    // by mpv itself (scripts/mpv-logo.lua), so it is in the picture in both
    // modes and under whatever the app draws over it. Unset is off, as is
    // anything but a corner or all four.
    // Settings → TV / Movie → Logo Image puts a picture of the user's own
    // there instead, made for the script as an overlay of the size it is
    // shown at.
    ChannelLogo logo;
    if (m_appCore) {
        const QString corner = m_appCore->get_setting(QString(), "video_logo").toString();
        const QString logoScript = m_appRoot + "/scripts/mpv-logo.lua";
        static const QStringList corners = { QStringLiteral("tl"), QStringLiteral("tr"),
                                             QStringLiteral("bl"), QStringLiteral("br"),
                                             QStringLiteral("all") };
        if (corners.contains(corner) && QFile::exists(logoScript)) {
            logo.corner = corner;
            const QString image = m_appCore->get_setting(QString(), "video_logo_image").toString();
            // What mpv draws on: the window's own session the size
            // VideoSurface asked for, in square pixels; a process the UI's
            // screen (setScreen()), whose pixels a tube's mode has narrower or
            // wider.
            QSize output = m_videoTargetSize;
            double pixelAspect = 1;
            if (!embedded) {
                output = m_screenSize;
                if (output.isEmpty()) {
                    const QScreen *screen = QGuiApplication::primaryScreen();
                    output = screen ? screen->size() * screen->devicePixelRatio() : QSize(640, 480);
                }
                if (m_tubeScreen && !output.isEmpty())
                    pixelAspect = (4.0 / 3) * output.height() / output.width();
            }
            if (!image.isEmpty()) {
                // Made once for a picture at a size, and kept for the
                // sessions after at it: reading and scaling it is work the
                // player waits on at every start.
                const QFileInfo info(image);
                const QString madeFor = image + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|')
                                        + QString::number(info.lastModified().toMSecsSinceEpoch()) + QLatin1Char('|')
                                        + QString::number(output.height()) + QLatin1Char('|') + QString::number(pixelAspect);
                if (madeFor == m_logoOverlayFor && QFile::exists(m_logoOverlayPath)) {
                    logo.width = m_logoOverlayWidth;
                    logo.height = m_logoOverlayHeight;
                } else if (writeLogoOverlay(image, m_logoOverlayPath, output.height(), pixelAspect, &logo.width, &logo.height)) {
                    m_logoOverlayFor = madeFor;
                    m_logoOverlayWidth = logo.width;
                    m_logoOverlayHeight = logo.height;
                } else {
                    logo.width = logo.height = 0;
                    m_logoOverlayFor.clear();
                }
            }
        }
    }
    return logo;
}

QStringList MpvController::trackArgs(const PlaybackRequest &request, bool embedded) const {
    QStringList args;
    if (request.playlistStart >= 0)
        args << QString("--playlist-start=%1").arg(request.playlistStart);
    if (request.startSeconds > 0.5f) {
        args << QString("--start=%1").arg(double(request.startSeconds), 0, 'f', 3);
        // For the first video alone, though it may not open: the script
        // clears it for the next.
        const QString startScript = m_appRoot + QLatin1String(kStartOnceScript);
        if (QFile::exists(startScript))
            args << QString("--script=%1").arg(startScript);
    }
    if (request.audioTrack > 0)
        args << QString("--aid=%1").arg(request.audioTrack);
    for (const QString &sf : request.subFiles)
        args << QString("--sub-file=%1").arg(sf);
    const int subTrack = request.subTrack;
    if (subTrack > 0)
        args << QString("--sid=%1").arg(subTrack);
    else if (subTrack < -1)
        // subs disabled or provided via transcode
        args << QStringLiteral("--sid=no");
    else if (subTrack == -1) {
        // forced subs only. An mpv older than 0.38 has no "forced" for the
        // first, and refuses to start with it: the second alone, its nearest
        // (it selects a forced track in the audio's language, whatever the
        // preferred languages, and nothing else). libmpv only leaves out an
        // option it refuses (EmbeddedMpv::start()).
        if (embedded || mpvTraits(mpvbin::locate(), m_dataRoot).forcedSubtitles)
            args << QStringLiteral("--subs-with-matching-audio=forced");
        args << QStringLiteral("--subs-fallback-forced=always");
    }
    else if (subTrack == 0) {
        // Always display subs, even if the audio and subtitle languages match
        args << QStringLiteral("--subs-with-matching-audio=yes") << QStringLiteral("--subs-fallback=yes");
        // Sub files given: mpv selects the first of them by itself.
        if (request.subFiles.isEmpty())
            // use embedded or auto-matched sub
            args << QStringLiteral("--sid=auto");
    }
    if (!request.subLangs.isEmpty())
        args << QString("--slang=%1").arg(request.subLangs.join(QStringLiteral(",")));

    if (request.loop)
        args << QStringLiteral("--loop-playlist=inf");
    if (request.shuffle)
        args << QStringLiteral("--shuffle");
    // How long a still image is shown before mpv advances (or EOFs back to the
    // menu). Global for the launch, so it covers every image in a mixed playlist;
    // mpv ignores it for video and animated formats.
    if (request.imageDurationSec > 0.0f)
        args << QString("--image-display-duration=%1").arg(double(request.imageDurationSec), 0, 'f', 1);
    if (request.muteAudio)
        args << QStringLiteral("--no-audio");
    // Settings → Sound → Audio Output: the sound card chosen, while it is plugged in;
    // inside the app, Auto's too, which a process has as ALSA's default
    // instead (its environment, startProcess()).
    args << m_sound.mpvArgs;
    // yt-dlp hook intercepts HTTP media URLs and can break Plex/Jellyfin
    // playback with spurious 401/400 errors — disabled unless the caller
    // explicitly opts in via extraArgs (e.g. YouTube passes --ytdl=yes).
    if (!asksForYtdl(request.extraArgs))
        args << QStringLiteral("--ytdl=no");
    args << request.extraArgs;
    // The servers' tokens, as headers of every request mpv makes for the
    // session. A process is handed them in a file (offCommandLine()).
    if (!request.plexToken.isEmpty()) {
        args << QString("--http-header-fields=X-Plex-Token:%1").arg(request.plexToken);
    }
    if (!request.jellyfinToken.isEmpty()) {
        args << QString("--http-header-fields=Authorization:MediaBrowser Token=\"%1\"").arg(request.jellyfinToken);
    }

    // A media server's stream: its certificate checked as the backend checked
    // it (util/ServerTrust.h), where mpv can. plex.direct certs are Let's
    // Encrypt-signed but ffmpeg's bundled CA bundle may not trust the full
    // chain: unchecked where the system couldn't either.
    const QUrl stream(request.url);
    const bool plexDirect = stream.host().endsWith(QStringLiteral(".plex.direct"));
    const QStringList checked = plexDirect || !request.jellyfinToken.isEmpty()
        ? servertrust::mpvArgs(stream, runtimefiles::path(QStringLiteral("osdos-authorities.pem")))
        : QStringList();
    if (!checked.isEmpty())
        args << checked;
    else if (plexDirect)
        args << QStringLiteral("--tls-verify=no");
    return args;
}

QStringList MpvController::presentationArgs(bool embedded) const {
    // The Pi 3 overlay plane can't crop; a picture drawn inside the app can.
    const bool noCrop = !embedded && cropUnavailable();
    QStringList args;
    // Scaling: how a picture of another shape fills the screen, a 16:9 film on
    // a 4:3 tube above all. 14:9 crops a little of the sides (panscan 0.43 is
    // 14:9 for a 16:9 picture), Pan & Scan all the bars' worth, and Anamorphic
    // squeezes the picture to fill the screen, for a TV set to 16:9. The
    // cropping ones need panscan, which the Pi3 overlay (smooth) path blanks
    // video under, so it keeps the whole picture there, matching the 1080p
    // Playback trade-off. The OSC's CROP button steps through all four live.
    const ScalingProperties scaling = scalingProperties(videoScaling(m_activeModule));
    if (!scaling.keepaspect)
        args << QStringLiteral("--keepaspect=no");
    else if (!noCrop && scaling.panscan > 0)
        args << QStringLiteral("--panscan=") + QString::number(scaling.panscan);
    // A tube's pixels aren't square (720×240 from a JAMMA board fills a 4:3
    // screen), and mpv takes them as square unless told the screen's shape:
    // 4:3, or the user's own in mpv.conf or mpv_video_args. The window's own
    // session is drawn on square ones in that shape instead (VideoSurface):
    // libmpv's render API leaves the screen's shape out.
    if (m_tubeScreen && !embedded
            && !userSetsScreenShape(m_appCore ? m_appCore->get_setting(QString(), "mpv_video_args").toString()
                                              : QString()))
        args << QStringLiteral("--monitoraspect=4:3");
    // Settings → Screen → Rotation turned on its side (TATE): the picture
    // turned to stand upright on it, against the way the monitor went (its
    // top to the right, the picture a quarter turn the other way). The
    // window's own session is drawn on the screen as one sees it and turned
    // with the menus (Main.qml), its subtitles and displays with it; mpv's
    // own window turns the picture alone, its subtitles and displays lying
    // across the screen as it is.
    if (!embedded && m_appCore) {
        const QString monitor = m_appCore->get_setting(QString(), "monitor").toString();
        if (monitor == QLatin1String("Turned Right"))
            args << QStringLiteral("--video-rotate=270");
        else if (monitor == QLatin1String("Turned Left"))
            args << QStringLiteral("--video-rotate=90");
    }

    // Video Levels: the RGB range mpv converts YUV into. Emitted only when the
    // user has overridden it, so "Auto" leaves both mpv's own default and
    // anything in their mpv.conf untouched. Sits before appendVideoArgs so an
    // explicit --video-output-levels inside the mpv_video_args override still
    // wins (later on the command line).
    const QString outputLevels = videoOutputLevels();
    if (!outputLevels.isEmpty())
        args << QStringLiteral("--video-output-levels=%1").arg(outputLevels);

    return args;
}

bool MpvController::presentationOption(const QString &arg) {
    static const QLatin1String kOptions[] = {
        QLatin1String("--keepaspect="), QLatin1String("--panscan="), QLatin1String("--monitoraspect="),
        QLatin1String("--video-rotate="), QLatin1String("--video-output-levels="),
    };
    return std::any_of(std::cbegin(kOptions), std::cend(kOptions),
                       [&arg](const QLatin1String &option) { return arg.startsWith(option); });
}

MpvController::PlaybackRequest MpvController::PlaybackRequest::fromMap(const QVariantMap &map) {
    PlaybackRequest request;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        const QString &key = it.key();
        const QVariant &value = it.value();
        if (key == QLatin1String("url"))                     request.url = value.toString();
        else if (key == QLatin1String("startSeconds"))       request.startSeconds = value.toFloat();
        else if (key == QLatin1String("audioTrack"))         request.audioTrack = value.toInt();
        else if (key == QLatin1String("subTrack"))           request.subTrack = value.toInt();
        else if (key == QLatin1String("subFiles"))           request.subFiles = value.toStringList();
        else if (key == QLatin1String("subLangs"))           request.subLangs = value.toStringList();
        else if (key == QLatin1String("loop"))               request.loop = value.toBool();
        else if (key == QLatin1String("playlistStart"))      request.playlistStart = value.toInt();
        else if (key == QLatin1String("transcodeOffsetSec")) request.transcodeOffsetSec = value.toFloat();
        else if (key == QLatin1String("plexToken"))          request.plexToken = value.toString();
        else if (key == QLatin1String("muteAudio"))          request.muteAudio = value.toBool();
        else if (key == QLatin1String("oscMode"))            request.oscMode = value.toString();
        else if (key == QLatin1String("shuffle"))            request.shuffle = value.toBool();
        else if (key == QLatin1String("subTitles"))          request.subTitles = value.toStringList();
        else if (key == QLatin1String("imageDurationSec"))   request.imageDurationSec = value.toFloat();
        else if (key == QLatin1String("imageContent"))       request.imageContent = value.toBool();
        else if (key == QLatin1String("extraArgs"))          request.extraArgs = value.toStringList();
        else if (key == QLatin1String("jellyfinToken"))      request.jellyfinToken = value.toString();
        else if (key == QLatin1String("extraUrls"))          request.extraUrls = value.toStringList();
        // A name mistyped would otherwise leave its field at its default
        // without a word.
        else qWarning("[MpvController] loadAndPlay: no such field \"%s\"", qPrintable(key));
    }
    return request;
}

void MpvController::loadAndPlay(const QVariantMap &request) {
    play(PlaybackRequest::fromMap(request));
}

void MpvController::play(const PlaybackRequest &request) {
    const float startSeconds = request.startSeconds;
    // The menu music stops before mpv opens the sound card; it plays again
    // once the session has ended (main.cpp) and the menus want it.
    MenuMusic::hold(QStringLiteral("video"));
    // Its player notes the new session afresh (noteSession), or leaves none,
    // and a session left with Browse is gone: this one takes its place.
    m_sessionNote.clear();
    m_sessionModule = m_activeModule;
    if (!m_leftNote.isEmpty()) {
        m_leftNote.clear();
        emit leftNoteChanged();
    }
    m_menuOnExit = false;
    // Its deck menu and screen saver stay as its mpv last said: the session
    // may go on (reattach() below), and a new one's mpv has neither up
    // (closeIpc()).
    // Transparent Background plays inside the app's own window, where the
    // menus can lie over the picture.
    const bool embedded = transparentBackground();
    placeRunFiles();
    m_sound = AudioOutput::forPlayer(embedded);
    QStringList args = sessionArgs(request, embedded);
    // What plays, after the options and a "--", so that a name beginning
    // with "-" is never taken for an option: mpv builds its playlist from
    // every word there. Absolute paths or URLs, extraUrls too; mpv options go
    // in extraArgs.
    const QStringList media = QStringList(request.url) + request.extraUrls;
    // The deck's keys, how a held one repeats (sendKey()), and audio as the
    // clock; ahead of the video arguments, so a setting's mpv_video_args
    // still has the last word. The keys' file only while it holds them: one
    // that couldn't be written is not named to mpv, which then keeps its own
    // bindings, and back still ends the video from here (backKey()).
    if (holdsOrWritten(m_inputConfPath, kInputConf))
        args << QString("--input-conf=%1").arg(m_inputConfPath);
    else
        qWarning("[MpvController] The keys' file for mpv couldn't be written: this video plays with mpv's own bindings");
    args << QStringLiteral("--input-ar-delay=%1").arg(kMpvRepeatDelayMs)
         << QStringLiteral("--input-ar-rate=%1").arg(kMpvRepeatsPerSecond)
         << QStringLiteral("--video-sync=audio");
    if (embedded) {
        appendEmbeddedVideoArgs(args, embeddedPlayer()->gpuAvailable());
        args << QStringLiteral("--") << media;
        // Chosen again while it plays behind the menus: the same session goes
        // on, full screen again (as takeBack() has it). Its start is the
        // module's resume point, which reattach() weighs, its sound card
        // follows Settings as it plays (followAudioOutput()), as its Scaling
        // and Video Levels do (followVideoSetting()), and its decoding and
        // drawing flags follow where it is drawn, which a GPU that failed to
        // take it changes since. How its picture is shown (presentationArgs())
        // follows Settings too, and is compared apart.
        QStringList drawing;
        appendEmbeddedVideoArgs(drawing, true);
        appendEmbeddedVideoArgs(drawing, false);
        auto comparable = [&drawing](QStringList a) {
            a.erase(std::remove_if(a.begin(), a.end(), [&drawing](const QString &x) {
                        return x.startsWith(QLatin1String("--start="))
                            || (x.startsWith(QLatin1String("--script=")) && x.endsWith(QLatin1String(kStartOnceScript)))
                            || x.startsWith(QLatin1String("--audio-device="))
                            || presentationOption(x) || drawing.contains(x);
                    }), a.end());
            return a;
        };
        auto picture = [](const QStringList &a) {
            QStringList flags;
            std::copy_if(a.cbegin(), a.cend(), std::back_inserter(flags), presentationOption);
            return flags;
        };
        if (m_background && m_embedded && m_embedded->running()
                && comparable(args) == comparable(m_sessionArgs)) {
            // Asked for with another Scaling or Video Levels than it was last
            // given (its module's own changed meanwhile): it takes them now.
            // As it was given, it keeps what its menu's CROP made of it.
            if (picture(args) != picture(m_sessionArgs)) {
                m_sessionArgs = args;
                followVideoSetting(QStringLiteral("video_scaling"));
                followVideoSetting(QStringLiteral("video_output_levels"));
            }
            reattach(startSeconds);
            return;
        }
    }

    retireProcess();
    // The session's start is watched afresh (watchStart()), with what it is
    // started with kept for a second try.
    m_launchArgs = args;
    m_launchMedia = media;
    m_softwareRetry = false;
    m_startFailed = false;
    m_started = false;
    m_pictureShown = false;
    m_startClock.invalidate();
    m_ipcWanted = false;
    endEmbedded();
    closeIpc(false, nullptr, nullptr);
    m_playlistPos = -1;
    m_paused      = false;
    m_lastEndFileReason.clear();
    m_lastEndFileError.clear();
    m_firstMpvError.clear();
    setFailure(QString(), QString(), false);
    m_pendingStartClear = startSeconds > 0.5f;

    // Stamp the log file so each session is identifiable when tailing over SSH.
    // Owner-only perms: mpv logs the options it is given (incl. auth headers) at
    // verbose level into --log-file, and it truncates rather than recreates the
    // file — so permissions set here survive the mpv session.
    {
        QFile lf(m_logFilePath);
        if (lf.open(QFile::Append | QFile::Text)) {
            lf.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            lf.write(QString("\n=== OSD/OS session start %1 ===\n    url: %2\n\n")
                         .arg(QDateTime::currentDateTime().toString(Qt::ISODate))
                         .arg(redactSecrets(request.url))
                         .toUtf8());
        }
    }
    // How much memory there was, video by video (util/Diagnostics): a Pi
    // running short shows here before it stalls.
    const QString memory = diagnostics::memoryLine();
    if (!memory.isEmpty())
        qInfo("[MpvController] memory as a video starts: %s", qPrintable(memory));

    // The session starts a tick later, so that its player's loading screen
    // is drawn first: starting mpv runs synchronously and, on the Pi,
    // switches the VT at once, suspending Qt's render thread before the
    // frame can paint. Another loadAndPlay(), or stop(), in the meantime
    // supersedes it.
    m_launchPending = true;
    m_pendingStartMs = int(startSeconds * 1000.0f);
    const int serial = ++m_launchSerial;
    QTimer::singleShot(kLaunchTickMs, this, [this, serial, args, media, embedded]() {
        launchAfterRetirement(serial, args, media, embedded);
    });
}

// Retire the session's process without waiting on the UI thread. Keep it
// alive until it exits: deleting a running QProcess can itself block.
void MpvController::retireProcess() {
    if (!m_process)
        return;
    QProcess *old = m_process;
    old->disconnect();
    if (old->state() != QProcess::NotRunning) {
        m_retiringProcess = old;
        m_retireClock.start();
        connect(old, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                old, &QObject::deleteLater);
        connect(old, &QProcess::errorOccurred, old, [old](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                old->deleteLater();
        });
        connect(old, &QProcess::started, old, [old]() { old->terminate(); });
        old->terminate();
        killUnlessGone(old, kRetireKillMs);
    } else {
        old->deleteLater();
    }
    m_process = nullptr;
}

void MpvController::whenScreenFree(int serial, std::function<void()> then) {
    if (serial != m_launchSerial)
        return;
    if (screenBusy()) {
        QTimer::singleShot(kScreenPollMs, this, [this, serial, then]() {
            whenScreenFree(serial, then);
        });
        return;
    }
    then();
}

void MpvController::launchAfterRetirement(int serial, const QStringList &args,
                                         const QStringList &media, bool embedded) {
    whenScreenFree(serial, [this, serial, args, media, embedded]() {
        // Played inside the app, the picture needs the screen back first, from
        // the process retired for it.
        if (embedded && m_headlessMode) {
            handBackScreen([this, serial, args, media]() {
                launchAfterRetirement(serial, args, media, true);
            });
            return;
        }
        QFile::remove(m_socketPath);
        m_launchPending = false;
        if (embedded)
            startEmbedded(args);
        else
            startProcess(args, media);
    });
}

void MpvController::stopAfterRetirement(int serial, int positionMs, const QString &reason) {
    whenScreenFree(serial, [this, serial, positionMs, reason]() {
        QFile::remove(m_socketPath);
        // Unless another session was asked for meanwhile: it is that one's now.
        handBackScreen([this, serial, positionMs, reason]() {
            if (serial == m_launchSerial)
                emit playbackEnded(positionMs, 0, reason);
        });
    });
}

bool MpvController::screenBusy() {
    if (m_handingBack)
        return true;
    // The core of a session played inside the window, replaced, is still on
    // its way out (EmbeddedMpv::retire()): the sound card and the decoder
    // are its until it has gone. One that never goes is given up on, as a
    // process is, or the next session would wait on it for good.
    if (m_embedded && m_embedded->retiring()) {
        if (m_embedded->retiringMs() < kRetireGiveUpMs)
            return true;
        m_embedded->abandonRetirement();
    }
    if (!m_retiringProcess || m_retiringProcess->state() == QProcess::NotRunning)
        return false;
    if (m_retireClock.elapsed() < kRetireGiveUpMs)
        return true;
    // Stuck where even a kill can't reach it (in a driver, or on a network
    // mount gone away). It still deletes itself if it ever ends; unparented,
    // so that the app quitting doesn't wait on it either.
    qWarning("[MpvController] mpv (pid %lld) is still there %d s after it was told to quit; "
             "going on without it", qint64(m_retiringProcess->processId()), kRetireGiveUpMs / 1000);
    m_retiringProcess->setParent(nullptr);
    m_retiringProcess = nullptr;
    return false;
}

// Ends a session that never got going as if mpv had just exited: the screen
// back first (should it have been handed over, or the process retired for
// this one have had it), then the report, and only for the launch still
// current (another may have started since).
void MpvController::endAtOnce(const QString &reason) {
    const int serial = m_launchSerial;
    QTimer::singleShot(0, this, [this, serial, reason]() {
        handBackScreen([this, serial, reason]() {
            if (serial == m_launchSerial)
                emit playbackEnded(0, 0, reason);
        });
    });
}

// Takes the IPC down after a session: no reconnecting, the timers off, what
// mpv last sent read (drain: readyRead and the end of the process are
// separate events, so its final end-file may still sit unread), the socket
// file gone, and with it what its process was handed in files of its own
// (offCommandLine(): a server's token), what it said was up over the picture
// (its deck menu, its screen saver) forgotten, and the position and duration
// it got to handed out and zeroed.
void MpvController::closeIpc(bool drain, int *pos, int *dur, bool *owed) {
    m_ipcWanted = false;
    m_reconnecting = false;
    m_commandsWaiting.clear();
    // Nothing is held down in a player that is over.
    m_keyDown.clear();
    m_keyUpTimer->stop();
    m_ipc->stopConnecting();
    m_watchdogTimer->stop();
    m_startTimer->stop();
    if (drain && m_ipc->state() == QLocalSocket::ConnectedState)
        onIpcReadyRead();
    // Where it got to, as its views last heard it: drained, it is told now,
    // as its last position would have been as it came.
    const bool due = std::exchange(m_positionDue, false);
    m_positionTimer->stop();
    if (due && drain)
        emit positionChanged(m_position);
    if (owed)
        *owed = due && !drain;
    m_positionNow = true;
    m_positionClock.invalidate();
    m_ipc->abort();
    QFile::remove(m_socketPath);
    QFile::remove(m_privateOptionsPath);
    QFile::remove(m_privateMediaPath);
    m_oscMenuShown = false;
    m_saverShown = false;
    if (pos) *pos = m_position;
    if (dur) *dur = m_duration;
    m_position = 0;
    m_duration = 0;
}

void MpvController::handBackScreen(std::function<void()> then) {
    if (!m_headlessMode || !m_handoff) {
        m_headlessMode = false;
        then();
        return;
    }
    // DisplayHandoff defers the DRM restore and VT switch (200 ms by default)
    // because mpv's last KMS atomic commit may still be pending in the vc4
    // driver at the moment the process exits. The next session waits for it
    // (screenBusy), so that the restore can't take the screen from it.
    m_handingBack = true;
    m_handoff->releaseDeferred(QLatin1String(kHandoffOwner), [this, then]() {
        m_handingBack = false;
        m_headlessMode = false;
        then();
    });
}

// Whether what a session plays is on this machine (a path, a file: URL)
// rather than on a server.
static bool localMedia(const QStringList &media) {
    const QString first = media.value(0);
    return !first.contains(QLatin1String("://")) || first.startsWith(QLatin1String("file://"));
}

// Whether a session's videos come over the network all the same: yt-dlp
// is to find them (a player's --ytdl=yes: a playlist with YouTube videos on
// it), or what plays is a playlist on this machine (.m3u, .m3u8) that lists
// addresses (a Jellyfin or Emby video on one of the Playlists module's).
static bool fetchedMedia(const QStringList &media, const QStringList &args) {
    const QString ytdl = lastOption(args, QLatin1String("ytdl"));
    if ((!ytdl.isEmpty() && ytdl != QLatin1String("no")) || (ytdl.isEmpty() && args.contains(QStringLiteral("--ytdl"))))
        return true;
    const QString first = media.value(0);
    const QString path = first.startsWith(QLatin1String("file://")) ? QUrl(first).toLocalFile() : first;
    if (!path.endsWith(QLatin1String(".m3u"), Qt::CaseInsensitive)
            && !path.endsWith(QLatin1String(".m3u8"), Qt::CaseInsensitive))
        return false;
    QFile list(path);
    if (!list.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    // Its first megabyte: a list longer than that is a file's own.
    qint64 read = 0;
    while (!list.atEnd() && read < (1 << 20)) {
        const QByteArray line = list.readLine();
        read += line.size();
        const QByteArray entry = line.trimmed();
        if (!entry.isEmpty() && !entry.startsWith('#') && entry.contains("://") && !entry.startsWith("file://"))
            return true;
    }
    return false;
}

// How long a session's mpv has to open what it plays, and, opened, to show
// its first picture: a server's or the web's as long as a stream takes,
// whether it is asked for by its address or through a playlist on the device.
int MpvController::startTimeoutMs(const QStringList &media, const QStringList &args, bool opened) {
    const int standIn = legacy::envInt("START_TIMEOUT_MS");
    if (standIn > 0)
        return standIn;
    if (localMedia(media) && !fetchedMedia(media, args))
        return opened ? kPictureLocalMs : kOpenLocalMs;
    return opened ? kPictureRemoteMs : kOpenRemoteMs;
}

QString MpvController::startFailureDetail(const QString &mpvSaid) const {
    const QString waited = QStringLiteral("mpv showed no picture in %1 seconds")
                               .arg(m_startClock.isValid() ? qRound(m_startClock.elapsed() / 1000.0) : 0);
    return mpvSaid.isEmpty() ? waited : waited + QLatin1Char('\n') + mpvSaid;
}

// A session's mpv can start and never show a picture: a hardware decoder
// that takes the video and hands no frame back, a driver's call that never
// returns. Its player then stood on a black screen, or on the loading
// screen's last frame, for good, with back the only way out. So every
// session's start is watched: from its mpv's start until it says it plays
// (core-idle off, playback-restart, a position past 0), with as long as
// opening what it plays may take, and a shorter while from there
// (file-loaded) to the first picture.
void MpvController::watchStart() {
    m_started = false;
    m_pictureShown = false;
    m_softwareAsked = false;
    m_startClock.start();
    m_startTimer->start(startTimeoutMs(m_launchMedia, m_launchArgs, false));
}

void MpvController::noteStarted() {
    if (m_started)
        return;
    m_started = true;
    m_startTimer->stop();
    if (m_softwareAsked || m_softwareRetry)
        qWarning("[MpvController] The video plays without the hardware decoder, %.1f s after its mpv started",
                 m_startClock.elapsed() / 1000.0);
}

// The session's first picture is up, and its player told, unless it plays on
// behind the menus with no player (reattach() tells the one that takes it).
void MpvController::notePicture() {
    noteStarted();
    if (m_pictureShown)
        return;
    m_pictureShown = true;
    if (!m_background || m_playerMenu)
        emit pictureShown();
}

// The watch's time is up with nothing shown. What the mpv was doing goes to
// the log, and the session is given what a decoder at fault needs, a step at
// a time: the mpv that is there told to decode on the CPU (it changes
// decoder as it plays, where it still listens); a new mpv in its place,
// started without the hardware decoder; and, with that showing nothing
// either, the session ended as failed, its player saying so with RETRY
// (PlaybackNotice) instead of a screen that stays black.
void MpvController::startTimedOut() {
    const bool process = m_process && m_process->state() != QProcess::NotRunning;
    if (m_started || (!process && !videoActive()))
        return;
    if (!m_softwareAsked)
        logStartState("has shown nothing");
    if (m_hardwareDecode && !m_softwareAsked && m_ipc->state() == QLocalSocket::ConnectedState) {
        qWarning("[MpvController] Telling mpv to decode the video without the hardware decoder");
        m_softwareAsked = true;
        sendCommand({"set_property", "hwdec", "no"});
        m_startTimer->start(startTimeoutMs(m_launchMedia, m_launchArgs, true));
        return;
    }
    // A core inside the window isn't started again by itself: one that
    // listens no more can hold the thread its next one is drawn on.
    if (m_hardwareDecode && process) {
        qWarning("[MpvController] Starting the video again without the hardware decoder");
        m_softwareRetry = true;
        relaunch();
        return;
    }
    qWarning("[MpvController] The video is given up: its player says it did not start");
    if (process) {
        m_startFailed = true;
        m_process->terminate();
        killUnlessGone(m_process, kRetireKillMs);
        return;
    }
    setFailure(QStringLiteral("The video did not start"), startFailureDetail(m_lastEndFileError), false);
    endEmbedded(QStringLiteral("failed"));
}

// The session started again as it was asked for (m_launchArgs), its mpv
// replaced as loadAndPlay() replaces one: the screen stays the session's,
// and its player hears nothing. Only a process is (startTimedOut()), so
// it is a process again.
void MpvController::relaunch() {
    retireProcess();
    closeIpc(false, nullptr, nullptr);
    m_lastEndFileReason.clear();
    m_lastEndFileError.clear();
    m_firstMpvError.clear();
    m_launchPending = true;
    const int serial = ++m_launchSerial;
    QTimer::singleShot(kLaunchTickMs, this, [this, serial]() {
        launchAfterRetirement(serial, m_launchArgs, m_launchMedia, false);
    });
}

// What a session that shows nothing was doing, for the log (Quit → Save
// Logs carries it): how long since its mpv started, whether its control
// connection was made, what each of the process's threads is in (a call on
// the decoder's or the screen's device says which never answered), and
// where mpv's own log ends, lines that may hold a server's token left out.
void MpvController::logStartState(const char *what) {
    const bool process = m_process && m_process->state() != QProcess::NotRunning;
    const QString who = process ? QStringLiteral("mpv (pid %1)").arg(m_process->processId())
                                : QStringLiteral("mpv inside the window");
    // A process is spoken to over its control connection; mpv inside the
    // window has none to make.
    const char *connection = !process ? ""
                           : m_ipc->state() == QLocalSocket::ConnectedState ? "control connection made, "
                                                                            : "control connection not made, ";
    qWarning("[MpvController] The video %s %.1f s after %s started (%s%s)", what,
             m_startClock.elapsed() / 1000.0, qPrintable(who), connection,
             m_hardwareDecode ? "hardware decoder asked for" : "decoded on the CPU");
    if (process) {
        const QStringList threads = diagnostics::threadStates(m_process->processId());
        for (const QString &thread : threads)
            qWarning("[MpvController]   thread %s", qPrintable(thread));
    }
    // A server's address goes too: its query can hold what no word gives away.
    static const QRegularExpression kToken(QStringLiteral("token|authorization|api[_-]?key|cookie|header|https?://"),
                                           QRegularExpression::CaseInsensitiveOption);
    const QStringList tail = logEnd(m_logFilePath, QLatin1String("=== OSD/OS session start"), 20);
    if (!tail.isEmpty())
        qWarning("[MpvController]   mpv's own log ends:");
    for (const QString &line : tail) {
        if (!line.contains(kToken))
            qWarning("[MpvController]   | %s", qPrintable(redactSecrets(line)));
    }
}

void MpvController::startProcess(QStringList args, const QStringList &media) {
    // Bundled sibling first, then PATH — see util/MpvLocator.h. Shared with the
    // audio-only spawners so a bundled-mpv or user-drop-in change lands in one
    // place.
    const QString bin = mpvbin::locate();
    if (bin.isEmpty()) {
        qWarning("[MpvController] mpv not found (no bundled sibling, none on PATH)");
        setFailure(QStringLiteral("mpv is not installed"), installhint::forProgram(QStringLiteral("mpv")), true);
        endAtOnce(QStringLiteral("failed"));
        return;
    }
    // A server's token goes to mpv in a file, not on its command line; with
    // no file to put it in, the session ends as one mpv couldn't be started
    // for.
    QStringList plays = media;
    if (!offCommandLine(args, plays)) {
        const QString folder = runtimefiles::dir();
        qWarning("[MpvController] Cannot start playback: what mpv is handed in a file could not be written");
        setFailure(QStringLiteral("mpv could not be started"),
                   folder.isEmpty() ? QStringLiteral("There is no folder for its files")
                                    : QStringLiteral("Its files could not be written in ") + folder, true);
        endAtOnce(QStringLiteral("failed"));
        return;
    }

    m_process = new QProcess(this);
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process,
            QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &MpvController::onProcessFinished);
    // An mpv that is there but can't run (a wrong architecture, a noexec
    // mount) never finishes: ended as a missing one is, with the screen back,
    // or a headless Pi would sit black, its keys going to a player that isn't.
    connect(m_process, &QProcess::errorOccurred, this, [this, proc = m_process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || proc != m_process)
            return;
        qWarning("[MpvController] mpv could not be started: %s", qPrintable(proc->errorString()));
        setFailure(QStringLiteral("mpv could not be started"), proc->errorString(), true);
        m_ipcWanted = false;
        m_ipc->stopConnecting();
        proc->deleteLater();
        m_process = nullptr;
        endAtOnce(QStringLiteral("failed"));
    });
    // mpv's own output, to the journal: what it plays among it, so without
    // the tokens and an address's sign-in (redactSecrets()), and without its
    // status line (AV: 00:12:34 / ..., a few times a second for the whole
    // film, which buried the lines that matter and wrote the journal to the
    // card all the while).
    connect(m_process, &QProcess::readyRead, this, [this]() {
        const QString out = redactSecrets(withoutStatusLines(QString::fromUtf8(m_process->readAll())));
        if (!out.isEmpty())
            qWarning("[mpv] %s", qPrintable(out));
        if (m_firstMpvError.isEmpty())
            m_firstMpvError = firstErrorLine(out);
        // Its picture is set up ("VO: [drm] 1920x1080 yuv420p"), which mpv
        // does with the first frame in hand: started, whatever becomes of
        // its control connection (watchStart()).
        if (out.contains(QLatin1String("VO: [")))
            notePicture();
    });
    m_headlessMode = DisplayHandoff::isHeadless();
    if (m_headlessMode && !(m_handoff && m_handoff->isHeldBy(QLatin1String(kHandoffOwner)))) {
        // First entry into headless mode: hand the display to mpv. (When the
        // hand-off is already ours, the last session ended for this one
        // without releasing the screen: it holds Qt's real VT, and acquiring
        // again would overwrite that with the free VT we are on now.) The
        // VT/DRM ordering that makes this work lives in DisplayHandoff::acquire().
        //
        // mpv deliberately does not check savedStateValid() here — playback has
        // always proceeded even when the CRTC state couldn't be captured.
        //
        // A refusal (-1) means another subsystem already owns the screen — e.g. a
        // takeover script is running and an NFC tap asked for playback. Launching
        // anyway would put mpv on a display it does not own, and its later release
        // would be rejected as an owner mismatch. Bail out the same way a missing
        // mpv binary does, with a deferred synthetic end so the caller's Player
        // view doesn't sit there waiting for a signal that never comes.
        if (m_handoff && m_handoff->acquire(QLatin1String(kHandoffOwner)) < 0) {
            qWarning("[MpvController] Cannot start playback: %s has the screen",
                     qPrintable(m_handoff->currentOwner()));
            setFailure(QStringLiteral("Another program has the screen"), m_handoff->currentOwner(), true);
            m_headlessMode = false;
            m_process->deleteLater();
            m_process = nullptr;
            endAtOnce(QStringLiteral("failed"));
            return;
        }
    }

    // The app's environment without what is the app's alone: Steam's overlay
    // of the wrong word size, whose loader error would otherwise read as
    // mpv's own (childenv::forProgram()).
    QProcessEnvironment env = childenv::forProgram(bin);
    env.insert("APP_ROOT", m_appRoot);
    // On a desktop (X11 or a Wayland compositor), prefer X11/Xwayland for
    // mpv — the Wayland VO stalls waiting for wl_surface frame-done
    // callbacks from labwc (the Pi compositor). But
    // only strip WAYLAND_DISPLAY when there is a DISPLAY to fall back to:
    // on a pure-Wayland session with no Xwayland DISPLAY exported to us
    // (e.g. the Steam Deck's KDE session launched from the file manager),
    // removing it would leave mpv with no output at all and it exits
    // instantly. In that case keep Wayland so mpv can open a window.
    if (!m_headlessMode && !qEnvironmentVariable("DISPLAY").trimmed().isEmpty())
        env.remove("WAYLAND_DISPLAY");
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    // Linux and the BSDs: mpv's OSD in the app's VCR font, through fontconfig.
    const QString fcConf = fcoverride::write(m_appRoot + "/assets/fonts");
    if (!fcConf.isEmpty())
        env.insert("FONTCONFIG_FILE", fcConf);
#endif
    // Settings → Sound → Audio Output's card as ALSA's default.
    m_sound.applyTo(env);
    m_process->setProcessEnvironment(env);

    if (!m_headlessMode) {
        // --no-native-fs avoids macOS Space-transition delays that can
        // prevent early OSD renders from appearing.
        args << "--fullscreen" << "--no-native-fs";
        // Playback follows the UI's display (app-level "display_index"). Only
        // when a non-default display is configured, so the default command
        // line is untouched. Which form of the option works depends on the
        // windowing system mpv itself ends up on:
        //  - macOS: numeric --fs-screen indexes NSScreen.screens, the same
        //    ordering Qt's screen list (and display_index) already relies on.
        //  - X11 / native Wayland: --fs-screen-name matched against the RandR
        //    output / wl_output name, which is exactly QScreen::name() there.
        //    (Numeric would mean Xinerama order, not guaranteed to match Qt's.)
        //  - Qt on Wayland but DISPLAY set: the environment above stripped
        //    WAYLAND_DISPLAY, so mpv runs on Xwayland where RandR outputs are
        //    named "XWAYLAND0..." and can't match QScreen::name(). Fall back
        //    to numeric — Xwayland's screen order follows wl_output
        //    announcement order like Qt's list does. Best effort; on a
        //    mismatch mpv warns and uses the current screen.
        if (m_displayIndex > 0) {
#ifdef Q_OS_MACOS
            args << QString("--fs-screen=%1").arg(m_displayIndex);
#else
            const bool mpvOnXwayland =
                QGuiApplication::platformName() == QLatin1String("wayland")
                && !qEnvironmentVariable("DISPLAY").trimmed().isEmpty();
            if (mpvOnXwayland || m_displayScreenName.isEmpty())
                args << QString("--fs-screen=%1").arg(m_displayIndex);
            else
                args << QString("--fs-screen-name=%1").arg(m_displayScreenName);
#endif
        }
    }
    // Headless, mpv reads no keyboard or mouse of its own (only the keys
    // sent over its control connection, MpvKeys.js's): the scripts of its
    // own reached by nothing else are left unloaded, where this mpv is
    // known to list their options (asked ahead, warmUp(); never waited for
    // here). Ahead of mpv_video_args, which keeps the last word. On a
    // desktop, mpv's window has the keyboard, and `i` still shows its
    // statistics.
    MpvTraits traits;
    if (m_headlessMode && knownTraits(bin, m_dataRoot, &traits))
        args << unusedScriptsOff(traits);
    appendVideoArgs(args);
    if (m_headlessMode)
        args << "--no-input-terminal";

    // The second try of a session that showed nothing: decoded on the
    // CPU, whatever the device's decoder list or mpv_video_args says
    // (the last word on the command line).
    if (m_softwareRetry)
        args << QStringLiteral("--hwdec=no");
    m_hardwareDecode = asksHardwareDecode(args);
    if (!plays.isEmpty())
        args << QStringLiteral("--") << plays;
    qDebug("[MpvController] launch: mpv %s", qPrintable(redactSecrets(args.join(QLatin1Char(' ')))));
    m_process->start(bin, args);
    // A start that failed at once (no process to fork: errorOccurred came
    // synchronously, and the session is over) has no socket to wait for.
    if (m_process && m_process->state() != QProcess::NotRunning) {
        m_ipcWanted = true;
        m_ipc->connectTo(m_socketPath);
        watchStart();
    }
}

bool MpvController::offCommandLine(QStringList &options, QStringList &media) {
    static const QLatin1String kHeader("--http-header-fields=");
    static const QLatin1String kSubFile("--sub-file=");
    // Nothing of the process before is handed to this one.
    QFile::remove(m_privateOptionsPath);
    QFile::remove(m_privateMediaPath);
    const bool subsHoldSecret = std::any_of(options.cbegin(), options.cend(), [](const QString &option) {
        return option.startsWith(kSubFile) && holdsSecret(option);
    });
    // Each is a line of its file: one with a line break of its own would be
    // read as two, the second an option, or a video, of whoever wrote it.
    bool oneLine = true;
    const auto value = [&oneLine](const QString &text) {
        if (text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r')))
            oneLine = false;
        return text;
    };
    QByteArray lines;
    QStringList kept;
    for (const QString &option : std::as_const(options)) {
        if (option.startsWith(kHeader))
            lines += configLine("http-header-fields-append", value(option.mid(kHeader.size())));
        else if (subsHoldSecret && option.startsWith(kSubFile))
            lines += configLine("sub-files-append", value(option.mid(kSubFile.size())));
        else
            kept << option;
    }
    QByteArray list;
    if (!media.isEmpty() && std::all_of(media.cbegin(), media.cend(), webAddress)
            && std::any_of(media.cbegin(), media.cend(), holdsSecret)) {
        list = "#EXTM3U\n";
        for (const QString &address : std::as_const(media))
            list += value(address).toUtf8() + '\n';
    }
    if (!oneLine) {
        qWarning("[MpvController] A header or an address with a line break in it is not handed to mpv");
        return false;
    }
    const QFileDevice::Permissions own = QFile::ReadOwner | QFile::WriteOwner;
    if (!lines.isEmpty()) {
        if (m_privateOptionsPath.isEmpty() || !writeFileAnew(m_privateOptionsPath, lines, own))
            return false;
        kept << QStringLiteral("--include=") + m_privateOptionsPath;
    }
    if (!list.isEmpty()) {
        if (m_privateMediaPath.isEmpty() || !writeFileAnew(m_privateMediaPath, list, own))
            return false;
        kept << QStringLiteral("--playlist=") + m_privateMediaPath;
        media.clear();
    }
    options = kept;
    return true;
}

void MpvController::stop() {
    // Not started yet (the tick loadAndPlay() waits): it never does, and for
    // its player it stopped where it was to start. Told as a process's exit
    // is, not from inside the player's own call; and as back would tell it
    // (backFromProcess()): a player with a menu of its own opens it there.
    if (m_launchPending) {
        const int serial = ++m_launchSerial;
        m_launchPending = false;
        // The keys asked of it meanwhile go with it (sendCommand()).
        m_commandsWaiting.clear();
        const int pos = m_pendingStartMs;
        const QString reason = m_menuOnExit ? QStringLiteral("menu") : QStringLiteral("stopped");
        m_menuOnExit = false;
        QTimer::singleShot(0, this, [this, serial, pos, reason]() {
            stopAfterRetirement(serial, pos, reason);
        });
        return;
    }
    // Left before its first picture, after a wait: what its mpv was doing,
    // for the log (once: the watch ends with it).
    if (!m_started && m_startTimer->isActive() && m_startClock.elapsed() >= kLeftEarlyMs) {
        logStartState("was left before it had shown anything,");
        m_startTimer->stop();
    }
    if (m_embedded && m_embedded->running()) {
        // finished() follows, as a process's exit does.
        m_embedded->quit();
        return;
    }
    if (m_ipc->state() == QLocalSocket::ConnectedState) {
        sendCommand({"quit"});
        // An mpv that never acts on it (stuck in a driver's call, or on a
        // mount gone away: it reads neither its quit nor a SIGTERM) is made
        // to go, as one retired for the next session is (loadAndPlay()).
        // Left to it, the screen stayed its on the Pi, and back did nothing
        // more.
        if (m_process)
            terminateUnlessGone(m_process, kQuitGraceMs);
    } else if (m_process && m_process->state() != QProcess::NotRunning) {
        m_process->terminate();
        killUnlessGone(m_process, kRetireKillMs);
    }
}

void MpvController::seekTo(int positionMs) {
    sendCommand({"seek", positionMs / 1000.0, "absolute+exact"});
}

void MpvController::sendKey(const QString &key, bool autoRepeat) {
    if (key == QLatin1String("ESC") || key == QLatin1String("BS")) {
        // Once per press: a held back has nothing more to do.
        if (!autoRepeat)
            backKey(key);
        return;
    }
    if (!autoRepeat) {
        // A new press ends the hold of any other key.
        releaseKeys();
        sendCommand({"keypress", key});
        return;
    }
    // A key held: down in mpv, which repeats it at its own pace (the
    // --input-ar-* options, play()) for as long as it is (the header says
    // why). Each repeat that comes keeps it down (kHeldKeyMs); the key's
    // release (releaseKeys()) or the end of its repeats lets it go. A key
    // whose binding doesn't repeat (the deck menu's ▲ ▼) is held for nothing.
    if (m_keyDown != key) {
        if (!m_keyDown.isEmpty())
            sendCommand({"keyup", m_keyDown});
        m_keyDown = key;
        sendCommand({"keydown", key});
    }
    m_keyUpTimer->start();
}

void MpvController::releaseKeys() {
    m_keyUpTimer->stop();
    if (m_keyDown.isEmpty())
        return;
    // By name: a keyup without one, which would let every key go, is a
    // crash in mpv 0.37 over the control connection.
    const QString key = std::exchange(m_keyDown, {});
    sendCommand({"keyup", key});
}

// Back is acted on here, at once, not sent to mpv as any key: input.conf
// maps that to osdos-menu, which comes back over the control connection to
// detachToMenus() or backFromProcess(), a round trip through mpv's input
// queue and the socket, and nothing at all while the connection is down or
// being made again. The deck's own menu and the screen saver still take it
// while they are up (their bindings are forced, and they say when they
// show). A keyboard's own Esc to an mpv process still comes that way.
//
// What became of each back is said in the log: it is the one key that leaves
// a video, and a back that did nothing is otherwise nowhere to be seen.
void MpvController::backKey(const QString &key) {
    if ((m_oscMenuShown || m_saverShown) && m_ipc->state() == QLocalSocket::ConnectedState) {
        qInfo("[MpvController] back: to mpv, whose own %s is up", m_saverShown ? "screen saver" : "menu");
        sendCommand({"keypress", key});
        return;
    }
    if (videoActive()) {
        // Behind the menus, or under its player's menu, nothing is left to
        // do for it.
        if (m_background) {
            qInfo("[MpvController] back: nothing to do, the video is behind the menus already%s",
                  m_playerMenu ? " (its player's menu is open)" : "");
            return;
        }
        qInfo("[MpvController] back: the video goes behind %s",
              m_sessionNote.value(QStringLiteral("menu")).toBool() ? "its player's menu" : "the menus");
        detachToMenus();
        return;
    }
    if ((m_process && m_process->state() != QProcess::NotRunning) || m_launchPending) {
        qInfo("[MpvController] back: %s%s", m_launchPending ? "the video is not started" : "mpv ends",
              m_sessionNote.value(QStringLiteral("menu")).toBool() ? ", for its player's menu" : "");
        backFromProcess();
        return;
    }
    qWarning("[MpvController] back with nothing playing, dropped");
}

void MpvController::showOsdSkipPrompt() {
    sendCommand({"script-message", "skip-overlay-state", "1"});
    sendCommand({"keypress", "DOWN"});
}

void MpvController::clearOsdPrompt() {
    sendCommand({"script-message", "skip-overlay-state", "0"});
}

void MpvController::onIpcReadyRead() {
    while (m_ipc->canReadLine()) {
        const QByteArray line = m_ipc->readLine().trimmed();
        const QJsonObject obj = QJsonDocument::fromJson(line).object();
        if (obj.isEmpty()) continue;
        const QString event = obj["event"].toString();
        // property-change is the hot path (fires many times per second), so test
        // it first; only other events pay for the end-file check below.
        if (event != "property-change") {
            // The start's watch: opened, what plays has a shorter while to
            // show its first picture; shown, it is over (watchStart()).
            if (event == "file-loaded" && !m_started && m_startTimer->isActive())
                m_startTimer->start(startTimeoutMs(m_launchMedia, m_launchArgs, true));
            else if (event == "playback-restart")
                notePicture();
            // A seek's result is shown at once: the position as it lands
            // (playback-restart), and the next that comes from either.
            if (event == "seek" || event == "playback-restart") {
                if (event == "playback-restart")
                    flushPosition();
                m_positionNow = true;
            }
            // mpv reports why playback ended: "eof" (played to the end),
            // "quit"/"stop" (user exited), "error", etc. Remember the last one
            // so onProcessFinished can distinguish a natural finish from a quit.
            // A playlist's next video: an earlier one's end isn't the
            // session's, should mpv go before this one ends.
            if (event == "start-file") {
                m_lastEndFileReason.clear();
                m_lastEndFileError.clear();
            } else if (event == "end-file") {
                m_lastEndFileReason = obj["reason"].toString();
                if (m_lastEndFileReason == QLatin1String("error"))
                    m_lastEndFileError = obj["file_error"].toString();
            } else if (event == "playback-restart" && m_pendingStartClear) {
                // --start is a global option that mpv re-applies on *every* file load,
                // and --loop-playlist reloads its entries on wrap. Left set, a resumed
                // file would restart at the resume offset on every loop lap (and every
                // later playlist entry would start there too) instead of at the
                // beginning. mpv only reads `start` when it loads a file, and
                // playback-restart means the initial seek is already done — so clearing
                // it here leaves the current playback alone while every subsequent load
                // begins at 0. Guarded so it fires once per session, not on every seek.
                // An entry that ends before it plays is mpv-start-once.lua's to clear it
                // after: from here it would come too late for the next one.
                m_pendingStartClear = false;
                sendCommand({"set_property", "start", "none"});
            } else if (event == "client-message") {
                const QJsonArray args = obj["args"].toArray();
                if (args.size() > 0) {
                    const QString msg = args[0].toString();
                    if (msg == "skip-segment")
                        emit skipRequested();
                    else if (msg == "osdos-menu")
                        videoActive() ? detachToMenus() : backFromProcess();
                    else if (msg == "cycle-sub")
                        emit subtitleCycleRequested();
                    else if (msg == "cycle-audio")
                        emit audioCycleRequested();
                    else if (msg == "osdos-osd-menu")
                        m_oscMenuShown = args.size() > 1 && args[1].toString() == QLatin1String("shown");
                    else if (msg == "osdos-screensaver")
                        m_saverShown = args.size() > 1 && args[1].toString() == QLatin1String("shown");
                }
            }
            continue;
        }

        m_lastIpcEventMs = QDateTime::currentMSecsSinceEpoch();

        const QString     name = obj["name"].toString();
        const QJsonValue  data = obj["data"];
        if (data.isNull() || data.isUndefined()) continue; // property unavailable during shutdown
        if (name == "pause") {
            m_paused = data.toBool();
            // Paused before its first picture: no longer a start to wait for.
            // Paused, its views have where it stopped, exactly.
            if (m_paused) {
                noteStarted();
                flushPosition();
            }
            continue;
        }
        if (name == "core-idle") {
            // Playing: its first picture is up (or its sound, with none).
            if (!data.toBool())
                notePicture();
            continue;
        }
        const double val = data.toDouble();
        // Behind the menus the session is no module's any more: it goes on
        // being followed, unreported, should it be chosen again. Under its
        // player's own menu it is still that player's.
        const bool report = !m_background || m_playerMenu;
        // In milliseconds, within an int: a corrupt file can claim a length
        // beyond it, which converted unbounded is undefined (negative on x86).
        const auto ms = [](double seconds) { return int(qBound(0.0, seconds * 1000.0, double(INT_MAX))); };
        if (name == "time-pos") {
            m_position = ms(val);
            if (m_position > 0)
                notePicture();
            if (report)
                reportPosition();
        } else if (name == "duration") {
            m_duration = ms(val);
            if (report)
                emit durationChanged(m_duration);
        } else if (name == "playlist-pos") {
            // On to another of the list's videos: where the last one got to
            // isn't where this one is. mpv has no time-pos for it until it
            // plays (null, skipped above), and an end in that gap would hand
            // its player the last video's position for this one.
            if (m_playlistPos >= 0 && int(val) != m_playlistPos) {
                // The last video's last position told first, as it came;
                // the next one's first at once.
                flushPosition();
                m_positionNow = true;
                m_position = 0;
                m_duration = 0;
            }
            m_playlistPos = int(val);
            if (report)
                emit playlistPosChanged(m_playlistPos);
        }
    }
}

// A video whose sound card couldn't be opened (busy, or none there) plays
// on without sound, and mpv then calls the whole file failed as it ends:
// exit code 2 from a process, "error" as the end's reason. The video
// played, so its player hears the end it had, not a failure to say
// "Playback failed" over and, for a server's, to try a transcode for.
bool MpvController::playedWithoutSound() const {
    return m_started && m_lastEndFileError.startsWith(QLatin1String("audio output"));
}

// Such a video's end: played out, or stopped on the way.
QString MpvController::endOfSilent(int positionMs, int durationMs) {
    qWarning("[MpvController] The video played without sound: the sound card could not be opened");
    const bool playedOut = durationMs > 0 && positionMs >= qMin(durationMs - 1000, int(durationMs * 0.98));
    return playedOut ? QStringLiteral("eof") : QStringLiteral("stopped");
}

// The position to the views (positionChanged): at once where it must be
// exact (the first of a session or of a playlist's video, as its loading
// screen goes; a seek's; paused), else at most every kPositionReportMs, the
// latest as that while is up. What it saves is exact all the same: a stop,
// an end and a pause tell the one waiting first (flushPosition()), and
// position() is always mpv's latest.
void MpvController::reportPosition() {
    const bool now = m_positionNow || m_paused || !m_positionClock.isValid()
                     || m_positionClock.elapsed() >= kPositionReportMs;
    if (now) {
        // At once until there is one to show (mpv says 0 first).
        if (m_position > 0)
            m_positionNow = false;
        emitPosition();
        return;
    }
    m_positionDue = true;
    if (!m_positionTimer->isActive())
        m_positionTimer->start(int(qMax<qint64>(1, kPositionReportMs - m_positionClock.elapsed())));
}

void MpvController::flushPosition() {
    if (m_positionDue)
        emitPosition();
}

void MpvController::emitPosition() {
    m_positionDue = false;
    m_positionTimer->stop();
    m_positionClock.start();
    emit positionChanged(m_position);
}

void MpvController::onProcessFinished() {
    int exitCode = m_process ? m_process->exitCode() : -1;
    if (m_process) {
        const QString remaining = redactSecrets(withoutStatusLines(QString::fromUtf8(m_process->readAll())));
        if (!remaining.isEmpty())
            qWarning("[mpv] %s", qPrintable(remaining));
        if (m_firstMpvError.isEmpty())
            m_firstMpvError = firstErrorLine(remaining);
    }
    if (exitCode != 0)
        qWarning("[MpvController] mpv exited with code %d", exitCode);
    // Drained: m_lastEndFileReason must be accurate, so a natural EOF reliably
    // triggers autoplay-next.
    int pos = 0, dur = 0;
    closeIpc(true, &pos, &dur);

    // Classify why mpv exited, once, so both the headless and desktop paths emit
    // the same playbackEnded reason:
    //   exit code 2          -> "failed"  (file could not be played; up to the module as to what to do. As an example: Plex attemps a retry in this case)
    //   another non-zero exit before it played, an error said -> "failed"
    //   end-file reason "eof"-> "eof"     (natural end; up to the module as to what to do. As an example: Plex autoplays next)
    //   anything else        -> "stopped" (user quit/stop, crash, or kill; a safe default)
    //   quit for its player's menu (backFromProcess) -> "menu", once the
    //   screen is the app's again; a video that ended on its own meanwhile
    //   ends as any.
    // One ended for showing nothing (startTimedOut()) failed too, as its
    // player hears it. One that played without sound did not: see
    // playedWithoutSound().
    const bool neverStarted = std::exchange(m_startFailed, false);
    const bool silent = !neverStarted && exitCode == 2 && playedWithoutSound();
    // An mpv that refused what it was started with (an option it doesn't
    // know in Settings → TV / Movie → Video Arguments) exits with 1 before
    // anything plays, its error said: failed too, not stopped, which left
    // every video ending at once with nothing said.
    const bool refused = exitCode != 0 && exitCode != 2 && !m_started && !m_firstMpvError.isEmpty();
    QString reason;
    if (silent)                            reason = endOfSilent(pos, dur);
    else if (exitCode == 2 || neverStarted || refused) reason = QStringLiteral("failed");
    else if (m_lastEndFileReason == "eof") reason = QStringLiteral("eof");
    else if (m_menuOnExit)                 reason = QStringLiteral("menu");
    else                                   reason = QStringLiteral("stopped");
    m_menuOnExit = false;
    // What mpv said of it: its own first line on the failure, else the
    // end-file's word for it ("loading failed").
    const bool failed = reason == QLatin1String("failed");
    const QString error = neverStarted ? QStringLiteral("The video did not start")
                                       : QStringLiteral("mpv could not play it");
    QString why = !m_firstMpvError.isEmpty() ? m_firstMpvError : m_lastEndFileError;
    if (neverStarted)
        why = startFailureDetail(why);

    // Told with the screen back, unless another session was asked for
    // meanwhile: the end isn't its.
    const int serial = m_launchSerial;
    handBackScreen([this, serial, pos, dur, reason, failed, error, why]() {
        if (serial != m_launchSerial)
            return;
        if (failed)
            setFailure(error, why, false);
        emit playbackEnded(pos, dur, reason);
    });
}

void MpvController::setFailure(const QString &error, const QString &detail, bool player) {
    if (m_lastError == error && m_lastErrorDetail == detail && m_playerFailed == player)
        return;
    m_lastError = error;
    m_lastErrorDetail = detail;
    m_playerFailed = player;
    emit lastErrorChanged();
}

void MpvController::logFailure(const QString &player, const QString &playing, const QString &why) {
    QString reason = why;
    if (reason.isEmpty()) {
        reason = m_lastError.isEmpty() ? QStringLiteral("mpv gave no reason") : m_lastError;
        if (!m_lastErrorDetail.isEmpty())
            reason += QStringLiteral(": ") + m_lastErrorDetail;
    }
    // One line, whatever the detail's own (how long mpv showed nothing, then
    // its word on it).
    static const QRegularExpression kLineBreak(QStringLiteral("\\s*\\n\\s*"));
    reason.replace(kLineBreak, QStringLiteral("; "));
    qWarning("[%s] %s: playback failed: %s", qPrintable(player),
             qPrintable(hostsOnly(redactSecrets(playing))), qPrintable(hostsOnly(redactSecrets(reason))));
}

void MpvController::sendCommand(const QJsonArray &args) {
    if (m_ipc->state() != QLocalSocket::ConnectedState) {
        // A session's connection takes a moment to come (and comes again
        // after a break): what is asked meanwhile waits for it, rather than
        // being lost, a few dozen commands at most. So does what is asked of
        // a session on its way (loadAndPlay()'s tick, the player it replaces
        // on its way out): its loading screen is up, and a key pressed over
        // it is for it. With no session wanted there is nothing to wait for.
        if ((m_ipcWanted || m_launchPending) && m_commandsWaiting.size() < kMostCommandsWaiting) {
            m_commandsWaiting << args;
            return;
        }
        qWarning("[MpvController] IPC not connected, dropping: %s",
                 QJsonDocument(QJsonObject{{"command", args}}).toJson(QJsonDocument::Compact).constData());
        return;
    }
    m_ipc->command(args);
}

MpvController::VideoProfile MpvController::detectVideoProfile() const {
#ifdef Q_OS_LINUX
    // By the board's model (util/Board). Pi 3 and Pi 4 both boot Fake KMS but
    // have different CPU budgets, so they get different decode paths; Pi 5
    // boots Full KMS and direct-renders with --vo=drm.
    switch (board::family()) {
    case board::Family::Pi5: return VideoProfile::PiFullKms;
    case board::Family::Pi4: return VideoProfile::Pi4;
    case board::Family::Pi3: return VideoProfile::Pi3;
    case board::Family::Other: break;
    }
#endif
    return VideoProfile::Generic;
}

QString MpvController::videoArgumentsLeftOut(const QString &line) const {
    QStringList refused;
    videoargs::of(line, &refused);
    return refused.join(QLatin1Char(' '));
}

void MpvController::appendVideoArgs(QStringList &args) const {
    // App-level "mpv_video_args" override replaces the auto-detected vo/hwdec
    // flags: its picture options as they are, and nothing else in it
    // (player/VideoArgs.h). Read here (not cached) so edits to config.json take
    // effect on the next playback without a rebuild — handy for per-device HW
    // tuning. One with no such option in it leaves the device's own.
    if (m_appCore) {
        QStringList refused;
        const QStringList own = videoargs::of(m_appCore->get_setting(QString(), "mpv_video_args").toString(), &refused);
        if (!refused.isEmpty())
            qWarning("[MpvController] Video Arguments: left out, not a picture option: %s",
                     qPrintable(refused.join(QLatin1Char(' '))));
        if (!own.isEmpty()) {
            args << own;
            return;
        }
    }

    if (m_headlessMode) {
        if (m_videoProfile == VideoProfile::Pi4) {
            // Pi 4B: native --vo=drm draws on the primary plane with precise KMS
            // page-flip timing (smooth cadence). drm-copy (HEVC, on rpivid) and
            // v4l2m2m-copy (H.264) keep decode on the hardware blocks but copy
            // frames back to RAM so they land on that
            // primary plane instead of the drmprime *overlay* plane — the overlay
            // path (vo=gpu zero-copy) decodes just as cheaply but its presentation
            // jitters into visible 24p judder. The copy + zimg downscale costs more
            // CPU (~50-70% across 4 cores) but the Pi4 has the headroom, and crop
            // (--panscan) works because frames go through the normal scaler.
            args << "--vo=drm" << "--hwdec=drm-copy,v4l2m2m-copy";
        } else if (m_videoProfile == VideoProfile::Pi3) {
            // Pi 3B/3B+: too weak for the copy + software-scale path above (it pegs
            // all four cores and gets choppy). Zero-copy v4l2m2m hands decoded frames
            // straight to a DRM overlay plane for the lowest possible CPU (~15%) with
            // smooth playback. The one trade-off: the overlay plane can't zoom/crop,
            // so mpv's --panscan (the OSC crop button) blanks the video on this path.
            // The "smooth_playback" setting (default ON) lets the user opt out: when
            // OFF we fall back to the crop-capable scaler path (--vo=drm) at the cost
            // of higher CPU and less smooth cadence.
            if (smoothPlaybackEnabled())
                args << "--vo=gpu" << "--gpu-context=drm" << "--hwdec=v4l2m2m";
            else
                args << "--vo=drm" << "--hwdec=v4l2m2m-copy";
        } else if (m_videoProfile == VideoProfile::PiFullKms) {
            // Pi 5 (Full KMS).
            // Note: Sometimes on Pi5+composite CRTs the Pi5 reports its composite raster
            // inconsistently (sometimes a narrow 704×432 instead of the standard 720×480i)
            // this can be accomodated for in mpv.conf via a monitorpixelaspect property or
            // in cmdline.txt/config.txt at the OS level vs hardcoding something here.
            args << "--vo=drm" << "--hwdec=auto-safe";
        } else {
#if defined(Q_PROCESSOR_X86)
            // A PC on its console: the GPU draws and scales on KMS, and
            // decodes through VA-API (Intel, AMD) or NVDEC. --vo=drm would
            // copy every frame back and scale it on the CPU, and auto-safe
            // leaves the copy-back decoders out, so a 4K or HEVC video
            // stutters on a small PC. A GPU mpv can't render on (no GBM) falls
            // back to --vo=drm, where VA-API's copy-back still decodes.
            args << "--vo=gpu,drm" << "--gpu-context=drm"
                 << "--hwdec=vaapi,vaapi-copy,nvdec-copy,no";
#else
            // Another board on its console: a safe fallback.
            args << "--vo=drm" << "--hwdec=auto-safe";
#endif
        }
        // The output the display preset names, which the launcher found for
        // the app's own screen (OSDOS_DRM_*): mpv plays on it too, in its mode,
        // where the board has more than one output on (a Pi 5 keeps HDMI on
        // beside a CRT, and the mode's lines pick its PAL or NTSC).
        const QString drmDevice = legacy::env("DRM_DEVICE");
        const QString drmConnector = legacy::env("DRM_CONNECTOR");
        if (!drmDevice.isEmpty() && !drmConnector.isEmpty()) {
            args << "--drm-device=" + drmDevice << "--drm-connector=" + drmConnector;
            const QString drmMode = legacy::env("DRM_MODE");
            if (!drmMode.isEmpty())
                args << "--drm-mode=" + drmMode;
        }
    } else {
#if defined(Q_OS_MACOS)
        // Apple Silicon: enable VideoToolbox HW decode (mpv's default is none).
        args << "--hwdec=videotoolbox";
#elif defined(Q_OS_WIN)
        // Windows: the GPU's decoder (D3D11) where mpv finds it safe.
        args << "--hwdec=auto-safe";
#elif defined(Q_OS_BSD4)
        // The BSDs: VA-API through Mesa where there is one, as mpv finds it safe.
        args << "--hwdec=auto-safe";
#elif defined(Q_OS_LINUX)
        // Desktop compositor (SteamDeck gamescope / KDE, x86_64 Intel/AMD): mpv
        // sets no hwdec by default, so decode falls back to software. This is an
        // explicit priority list rather than auto-safe because auto-safe also
        // considers Vulkan video decode, and on a host where neither NVDEC nor
        // VA-API can initialise it walks all the way down to that: on Batocera
        // with an NVIDIA GPU (no usable nvidia_drv_video.so, "Could not create
        // device" for cuda) mpv picked h264-vulkan, presented exactly one frame
        // and then deadlocked with the demuxer still buffering — a hard freeze
        // needing SIGKILL. The Vulkan *output* path is fine and stays in use; only
        // Vulkan decoding is excluded. VA-API still wins on the Deck's AMD APU and
        // on Intel/AMD, NVDEC covers NVIDIA where it actually initialises, the
        // -copy variants catch hosts whose VO interop is unavailable, and the
        // trailing "no" degrades to software instead of hanging.
        // Fully overridable via the mpv_video_args setting handled above.
        // A Raspberry Pi with a desktop (Raspberry Pi OS's labwc or X11) has
        // neither: its own decoders, as copies, as libmpv's are in its window
        // (the hardware frames would need the window system's display).
        switch (m_videoProfile) {
        case VideoProfile::Pi4:
            args << "--hwdec=drm-copy,v4l2m2m-copy";
            break;
        case VideoProfile::Pi3:
            args << "--hwdec=v4l2m2m-copy";
            break;
        case VideoProfile::PiFullKms:
            args << "--hwdec=auto-copy-safe";
            break;
        case VideoProfile::Generic:
            args << "--hwdec=vaapi,nvdec,vaapi-copy,nvdec-copy,no";
            break;
        }
#endif
        // Any other desktop: leave mpv's defaults untouched.
    }
}

QStringList MpvController::osdFontArgs() const {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    return { QStringLiteral("--osd-fonts-dir=") + m_appRoot + QStringLiteral("/assets/fonts") };
#else
    return {};
#endif
}

bool MpvController::smoothPlaybackEnabled() const {
    // Default ON: only an explicit "Off" opts out. Stored by Settings as a string
    // ("On"/"Off") via the list_single row, so compare on the string form.
    if (!m_appCore)
        return true;
    const QVariant v = m_appCore->get_setting(QString(), "smooth_playback");
    if (!v.isValid() || v.toString().isEmpty())
        return true;
    return v.toString().compare(QStringLiteral("Off"), Qt::CaseInsensitive) != 0;
}

void MpvController::setTargetDisplay(int index, const QString &screenName) {
    m_displayIndex      = index;
    m_displayScreenName = screenName;
}

void MpvController::setScreen(bool tube, const QSize &size) {
    m_tubeScreen = tube;
    m_screenSize = size;
}

bool MpvController::autoCropEnabled() const {
    // Default OFF: only an explicit "On" opts in. Stored as a string ("On"/"Off")
    // by the list_single row Settings had for it before Scaling, so compare on
    // the string form.
    if (!m_appCore)
        return false;
    const QVariant v = m_appCore->get_setting(QString(), "auto_crop");
    return v.toString().compare(QStringLiteral("On"), Qt::CaseInsensitive) == 0;
}

QString MpvController::videoScaling(const QString &module) const {
    if (!m_appCore)
        return QStringLiteral("Letterbox");
    if (!module.isEmpty()) {
        const QString own = m_appCore->get_setting(module, "video_scaling").toString();
        if (!own.isEmpty() && own.compare(QStringLiteral("Default"), Qt::CaseInsensitive) != 0)
            return own;
    }
    const QString app = m_appCore->get_setting(QString(), "video_scaling").toString();
    if (!app.isEmpty())
        return app;
    return autoCropEnabled() ? QStringLiteral("Pan & Scan") : QStringLiteral("Letterbox");
}

MpvController::ScalingProperties MpvController::scalingProperties(const QString &scaling) {
    if (scaling == QLatin1String("Anamorphic"))
        return { false, 0.0 };
    if (scaling == QLatin1String("Pan & Scan"))
        return { true, 1.0 };
    if (scaling == QLatin1String("14:9"))
        return { true, 0.43 };
    return { true, 0.0 };
}

QString MpvController::videoOutputLevels() const {
    // Default "Auto" → no flag at all, leaving mpv's own default (full-range RGB
    // out) and anything the user set in mpv.conf in place. Stored by Settings as
    // a string ("Auto"/"Limited"/"Full") via the list_single row, so compare on
    // the string form.
    if (!m_appCore)
        return {};
    const QString v = m_appCore->get_setting(QString(), "video_output_levels").toString();
    if (v.compare(QStringLiteral("Limited"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("limited");
    if (v.compare(QStringLiteral("Full"), Qt::CaseInsensitive) == 0)
        return QStringLiteral("full");
    return {};
}

bool MpvController::cropUnavailable() const {
    // The Pi 3 smooth (overlay-plane) path is the one decode path that can't
    // crop/zoom: --panscan blanks the video there. (Ignores the mpv_video_args
    // override — the setting still reflects intent.)
    return m_videoProfile == VideoProfile::Pi3 && smoothPlaybackEnabled();
}

bool MpvController::hasSmoothPlaybackTradeoff() const {
    // Only the Pi 3 overlay path sacrifices crop/zoom for smoothness. Every other
    // profile (Pi 4 copy path, Pi 5 --vo=drm, a PC's console, desktop) can already crop, so
    // the toggle would be a no-op there, and Settings marks it unavailable.
    return m_videoProfile == VideoProfile::Pi3;
}

// ---------------------------------------------------------------------------
// Transparent Background: sessions played inside the app's own window
// ---------------------------------------------------------------------------

bool MpvController::embeddedMissing() {
    if (m_embeddedKnown)
        return !EmbeddedMpv::available();
    if (!m_embeddedAsked) {
        m_embeddedAsked = true;
        // Told on the app's thread, where this object may be gone by then.
        QThreadPool::globalInstance()->start([self = QPointer<MpvController>(this)] {
            EmbeddedMpv::available();
            QMetaObject::invokeMethod(qApp, [self] {
                if (!self)
                    return;
                self->m_embeddedKnown = true;
                emit self->embeddedChecked();
            }, Qt::QueuedConnection);
        });
    }
    return false;
}

void MpvController::warmUp() {
    // What the mpv binary says of itself (mpvTraits()), asked here off the
    // app's thread rather than at the first video that needs it: tens of
    // milliseconds on a PC, a good part of a second on a Pi after a boot.
    // Once it is in the data folder, there is nothing to ask at all.
    QThreadPool::globalInstance()->start([bin = mpvbin::locate(), data = m_dataRoot] { mpvTraits(bin, data); });
    // By the setting alone: transparentBackground() would open the library
    // here, on the app's thread, which is the wait this is for.
    if (!transparentBackgroundAsked())
        return;
    QThreadPool::globalInstance()->start([] { EmbeddedMpv::available(); });
}

bool MpvController::transparentBackground() const {
    return transparentBackgroundAsked() && EmbeddedMpv::available();
}

bool MpvController::transparentBackgroundAsked() const {
    return m_appCore && asksForTransparentBackground(m_appCore->get_setting(QString(), "transparent_background"));
}

bool MpvController::asksForTransparentBackground(const QVariant &value) const {
    // How solid the menus' ground is over the picture, 0 to 100, Settings'
    // TRANSPARENT … SOLID slider (SOLID hides the picture, which plays on), or
    // Off. Its first values were words: On (clear) and Dim (60).
    const QString v = value.toString().trimmed();
    bool on = v.compare(QStringLiteral("On"), Qt::CaseInsensitive) == 0
              || v.compare(QStringLiteral("Dim"), Qt::CaseInsensitive) == 0;
    if (!on)
        v.toInt(&on);
    return on;
}

bool MpvController::videoActive() const {
    return m_embedded && m_embedded->running();
}

bool MpvController::takesBack() const {
    if (m_launchPending || (m_process && m_process->state() != QProcess::NotRunning))
        return true;
    return videoActive() && !m_background;
}

QImage MpvController::videoFrame() const {
    return m_embedded ? m_embedded->frame() : QImage();
}

bool MpvController::videoOnGpu() const {
    return m_embedded && m_embedded->gpuRendering();
}

EmbeddedMpv::GpuFrame MpvController::videoGpuFrame() {
    return m_embedded ? m_embedded->gpuFrame() : EmbeddedMpv::GpuFrame();
}

void MpvController::setVideoTargetSize(const QSize &size) {
    m_videoTargetSize = size;
    if (m_embedded)
        m_embedded->setTargetSize(size);
}

void MpvController::setVideoShown(bool shown) {
    m_videoShown = shown;
    if (m_embedded)
        m_embedded->setShown(shown);
}

void MpvController::stopBackground() {
    if (m_background)
        stop();
}

void MpvController::noteSession(const QVariantMap &note) {
    // Only a session played inside the window is left behind the menus
    // (backgroundNote), but a process's says whether back opens a menu.
    m_sessionNote = note;
}

void MpvController::leaveSession() {
    if (m_sessionNote.isEmpty() || m_leftNote == m_sessionNote)
        return;
    m_leftNote = m_sessionNote;
    emit leftNoteChanged();
}

void MpvController::appendEmbeddedVideoArgs(QStringList &args, bool gpu) const {
    // The mpv_video_args override is for mpv's own outputs, so not used here.
    // Drawn on the GPU, the decoders' frames go to it as they are: drm (HEVC)
    // and v4l2m2m (H.264) on a Pi 4 or 3, NVDEC on a PC, each ahead of its
    // copy-back mode, which mpv falls back to where it can't hand frames over
    // (and the software renderer, should the GPU fail, takes). VA-API only as
    // a copy: its frames would need the window system's display, which mpv
    // isn't given. mpv's passes between render into 8-bit textures rather
    // than half floats: half the memory traffic for the Pi's GPU. On a Pi the
    // GPU enlarges with mpv's fast profile (bilinear), but shrinks a picture
    // with hermite widened to the scale, as mpv does by default, so a 1080p
    // or 4K one brought down to a CRT's lines doesn't shimmer, and dithers as
    // the software renderer does, so gradients don't band.
    switch (m_videoProfile) {
    case VideoProfile::Pi4:
        args << (gpu ? QStringLiteral("--hwdec=drm,v4l2m2m,drm-copy,v4l2m2m-copy")
                     : QStringLiteral("--hwdec=drm-copy,v4l2m2m-copy"));
        break;
    case VideoProfile::Pi3:
        args << (gpu ? QStringLiteral("--hwdec=v4l2m2m,v4l2m2m-copy")
                     : QStringLiteral("--hwdec=v4l2m2m-copy"));
        break;
    case VideoProfile::PiFullKms:
        // A Pi 5's working decoder for H.264 and HEVC is FFmpeg's Vulkan one
        // (vulkan-copy, which auto-copy-safe picks there), whose frames
        // reach mpv's OpenGL renderer only as copies.
        args << QStringLiteral("--hwdec=auto-copy-safe");
        break;
    case VideoProfile::Generic:
#if defined(Q_OS_MACOS)
        args << QStringLiteral("--hwdec=videotoolbox-copy");
#elif defined(Q_OS_WIN)
        args << QStringLiteral("--hwdec=auto-copy-safe");
#elif defined(Q_OS_BSD4)
        args << QStringLiteral("--hwdec=auto-copy-safe");
#elif defined(Q_OS_LINUX)
        args << (gpu ? QStringLiteral("--hwdec=nvdec,vaapi-copy,nvdec-copy,no")
                     : QStringLiteral("--hwdec=vaapi-copy,nvdec-copy,no"));
#endif
        break;
    }
    // A Pi 4's and a Pi 3's frames reach the GPU one way, as DRM buffers
    // (drmprime). Left to itself under the render API, mpv sets up every way
    // it was built with at every video, NVIDIA's among them, whose library
    // the journal is told is missing each time ("Cannot load libcuda.so.1").
    if (gpu && (m_videoProfile == VideoProfile::Pi4 || m_videoProfile == VideoProfile::Pi3))
        args << QStringLiteral("--gpu-hwdec-interop=drmprime");
    if (gpu)
        args << QStringLiteral("--fbo-format=rgba8");
    if (gpu && m_videoProfile != VideoProfile::Generic)
        args << QStringLiteral("--profile=fast") << QStringLiteral("--dscale=hermite")
             << QStringLiteral("--correct-downscaling=yes") << QStringLiteral("--dither=fruit");
}

EmbeddedMpv *MpvController::embeddedPlayer() {
    if (!m_embedded) {
        m_embedded = new EmbeddedMpv(this);
        m_embedded->setTargetSize(m_videoTargetSize);
        m_embedded->setShown(m_videoShown);
        connect(m_embedded, &EmbeddedMpv::frameReady, this, &MpvController::videoFrameReady);
        connect(m_embedded, &EmbeddedMpv::finished, this, &MpvController::onEmbeddedFinished);
    }
    return m_embedded;
}

void MpvController::startEmbedded(const QStringList &args) {
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    // mpv draws its OSD (the deck's menu) in the app's VCR font: libass finds
    // it through fontconfig, set up as for an mpv process of its own. Only
    // fontconfig set up afterwards reads this; Qt's own already is. The
    // app's alone: a program the app starts gets the value from before.
    const QString fcConf = fcoverride::write(m_appRoot + "/assets/fonts");
    if (!fcConf.isEmpty())
        childenv::setForAppAlone("FONTCONFIG_FILE", fcConf.toUtf8());
#endif
    // The screen stays the app's, even headless: nothing to hand over.
    m_headlessMode = false;
    m_hardwareDecode = asksHardwareDecode(args);
    qDebug("[MpvController] embedded launch: mpv %s", qPrintable(redactSecrets(args.join(QLatin1Char(' ')))));
    if (!embeddedPlayer()->start(args)) {
        qWarning("[MpvController] Cannot start playback: libmpv could not be set up");
        setFailure(QStringLiteral("The player inside the window could not be set up"),
                   QStringLiteral("libmpv could not be started"), true);
        endAtOnce(QStringLiteral("failed"));
        return;
    }
    // The session as it was asked for, to know it when it is asked for again.
    m_sessionArgs = args;
    emit videoActiveChanged();
    m_ipcWanted = true;
    m_ipc->connectTo(m_socketPath);
    watchStart();
}

void MpvController::endEmbedded(const QString &reason) {
    if (!m_embedded || !m_embedded->running())
        return;
    // Its core goes on a thread of its own: taking it down holds the GUI
    // thread for as long as its decoder, sound output and scripts take to
    // end, a loading screen standing still meanwhile. The next session
    // waits for it (screenBusy()).
    m_embedded->retire();
    // Its control connection with it: left, it would be made again, to a
    // socket of a session that is over.
    const EmbeddedEnd end = closeEmbeddedSession(false);
    // Its player still had it, full screen or under its own menu, and
    // something else took the screen: for it, playback stopped. Told a tick
    // later, as a process's end is, and not when another session was asked
    // for in its place (loadAndPlay(), whose serial moves on first): a player
    // is never told from inside its own call, nor of a session that was
    // never its. Left behind the menus, its module took it as stopped when
    // back left it there.
    if (end.wasMenu || !end.wasBackground) {
        const int serial = m_launchSerial;
        QTimer::singleShot(0, this, [this, serial, end, reason]() {
            if (serial != m_launchSerial)
                return;
            // Where it got to, as it last came, before its end.
            if (end.owed)
                emit positionChanged(end.pos);
            emit playbackEnded(end.pos, end.dur, reason);
        });
    }
}

MpvController::EmbeddedEnd MpvController::closeEmbeddedSession(bool drain) {
    EmbeddedEnd end;
    closeIpc(drain, &end.pos, &end.dur, &end.owed);
    m_sessionArgs.clear();
    m_sessionNote.clear();
    end.wasBackground = m_background;
    end.wasMenu = std::exchange(m_playerMenu, false);
    if (m_background) {
        m_background = false;
        emit backgroundChanged();
    }
    emit videoActiveChanged();
    return end;
}

void MpvController::onEmbeddedFinished(const QString &lastEndReason) {
    const EmbeddedEnd end = closeEmbeddedSession(true);
    const int pos = end.pos, dur = end.dur;
    // Its module took it as stopped already, when back left it behind the
    // menus; not so a player with its menu open over it.
    if (end.wasBackground && !end.wasMenu)
        return;
    // Why mpv called the end an error, from the core itself: the same word
    // over the control connection may not have been read as the core went,
    // and a video that only played without sound was then called failed.
    if (lastEndReason == QLatin1String("error") && m_lastEndFileError.isEmpty() && m_embedded)
        m_lastEndFileError = m_embedded->lastEndError();
    // The same reasons as a process's: a file mpv couldn't play is "failed",
    // the playlist played out "eof", anything else (quit) "stopped".
    QString reason;
    if (lastEndReason == QLatin1String("error"))
        reason = playedWithoutSound() ? endOfSilent(pos, dur) : QStringLiteral("failed");
    else if (lastEndReason == QLatin1String("eof")) reason = QStringLiteral("eof");
    else                                            reason = QStringLiteral("stopped");
    if (reason == QLatin1String("failed"))
        setFailure(QStringLiteral("mpv could not play it"), m_lastEndFileError, false);
    emit playbackEnded(pos, dur, reason);
}

void MpvController::detachToMenus() {
    if (!m_embedded || !m_embedded->running() || m_background)
        return;
    // Where it is, exactly, before it goes behind the menus: no module's
    // views hear it there.
    flushPosition();
    m_background = true;
    m_detachPositionMs = m_position;
    m_playerMenu = m_sessionNote.value(QStringLiteral("menu")).toBool();
    emit backgroundChanged();
    // The deck's own menu, if it is open, goes with the full-screen view.
    sendCommand({"script-message", "osdos-osd-menu-hide"});
    // A player with a menu of its own opens it over the picture, and the
    // session stays its.
    if (m_playerMenu) {
        emit playerMenuRequested();
        return;
    }
    // For any other module, playback stopped here: it saves where it got to
    // and goes back to the menus, which now lie over the picture.
    emit playbackEnded(m_position, m_duration, QStringLiteral("stopped"));
}

void MpvController::backFromProcess() {
    // mpv has the screen while it plays, so nothing of the app's can lie over
    // the picture: the video ends, and its player's menu, if it has one,
    // opens in its place (onProcessFinished). Its player starts it again where
    // it was as the menu closes.
    m_menuOnExit = m_sessionNote.value(QStringLiteral("menu")).toBool();
    stop();
}

void MpvController::closePlayerMenu() {
    if (!m_playerMenu)
        return;
    m_playerMenu = false;
    m_background = false;
    emit backgroundChanged();
}

void MpvController::leavePlayerMenu() {
    if (!m_playerMenu)
        return;
    m_playerMenu = false;
    // As back without a menu: its player takes it as stopped, saves where it
    // is now, and goes back to its module's menus, the picture going on
    // behind them. Chosen again from there, it carries on (takeBack()).
    m_detachPositionMs = m_position;
    flushPosition();
    emit playbackEnded(m_position, m_duration, QStringLiteral("stopped"));
}

void MpvController::followAudioOutput() {
    // A video playing inside the app, behind the menus, goes on through the
    // card chosen, or Auto's. An mpv process can't be playing while Settings
    // is up; the next one is started with it.
    if (!m_embedded || !m_embedded->running())
        return;
    const QString device = AudioOutput::mpvDevice();
    setVideoProperty(QStringLiteral("audio-device"), device.isEmpty() ? QStringLiteral("auto") : device);
}

void MpvController::followVideoSetting(const QString &key) {
    // Only a video inside the app can be playing while Settings is up; an
    // mpv process starts with the settings as they are then. A module's own
    // Scaling stays its video's: the app's is what it has on Default.
    if (!m_embedded || !m_embedded->running())
        return;
    // Through sendCommand(), not setVideoProperty(): asked while the
    // session's control connection is still on its way, it waits for it.
    if (key == QLatin1String("video_scaling")) {
        const ScalingProperties scaling = scalingProperties(videoScaling(m_sessionModule));
        sendCommand({"set_property", "keepaspect", scaling.keepaspect});
        sendCommand({"set_property", "panscan", scaling.panscan});
    } else if (key == QLatin1String("video_output_levels")) {
        const QString levels = videoOutputLevels();
        sendCommand({"set_property", "video-output-levels", levels.isEmpty() ? QStringLiteral("auto") : levels});
    }
}

void MpvController::setVideoProperty(const QString &name, const QVariant &value) {
    if (m_ipc->state() != QLocalSocket::ConnectedState)
        return;
    sendCommand({"set_property", name, QJsonValue::fromVariant(value)});
}

void MpvController::applyScaling(const QString &scaling) {
    const bool app = scaling.isEmpty() || scaling.compare(QStringLiteral("Default"), Qt::CaseInsensitive) == 0;
    const ScalingProperties properties = scalingProperties(app ? videoScaling(QString()) : scaling);
    setVideoProperty(QStringLiteral("keepaspect"), properties.keepaspect);
    setVideoProperty(QStringLiteral("panscan"), properties.panscan);
}

void MpvController::reattach(float startSeconds) {
    m_background = false;
    emit backgroundChanged();
    // The module asks to resume where back left it (the point it saved then):
    // that is carrying on where it is now. Anything else, from the start say,
    // it gets. None asked (takeBack()): it carries on.
    const double start = startSeconds > 0.5f ? double(startSeconds) : 0.0;
    if (startSeconds >= 0.0f && std::abs(start * 1000.0 - m_detachPositionMs) > 1500.0)
        sendCommand({"seek", start, "absolute"});
    emit durationChanged(m_duration);
    if (m_playlistPos >= 0)
        emit playlistPosChanged(m_playlistPos);
    emitPosition();
    if (m_pictureShown)
        emit pictureShown();
}

bool MpvController::takeBack() {
    if (!m_background || !videoActive())
        return false;
    reattach(-1.0f);
    return true;
}
