#include "ArcadeBackend.h"
#include "CoinKey.h"
#include "EngineVersions.h"
#include "../scripts/ScriptLauncher.h"
#include "../../AppCore.h"
#include "../../audio/AudioOutput.h"
#include "../../input/ControllerProfile.h"
#include "../../util/AppImage.h"
#include "../../util/AtomicFile.h"
#include "../../util/BackgroundWork.h"
#include "../../util/ChildEnvironment.h"
#include "../../util/DeviceName.h"
#include "../../util/Disc.h"
#include "../../util/DisplayHandoff.h"
#include "../../util/FileText.h"
#include "../../util/Flatpak.h"
#include "../../util/LegacyNames.h"
#include "../../util/ProcessOver.h"
#include "../../util/RowList.h"
#include "../../util/RecompSdl.h"
#include "../../util/ZipFiles.h"
#include "../../wifi/LinkAdvice.h"
#include "../../system/SystemLocale.h"
#include "ArcadeDb.h"
#include "FbneoInstaller.h"
#include "GameSystem.h"
#include "LanRooms.h"
#include "PadHold.h"
#include "ProgramInstaller.h"
#include "Recomp.h"
#include "Http.h"
#include "Libretro.h"
#include "RetroAchievements.h"
#include "RetroAchievementsAccount.h"
#include <QDateTime>
#include <QDir>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTimeZone>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QVersionNumber>
#include <QFuture>
#include <QSysInfo>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <utility>

namespace {

const QString kModuleId = QStringLiteral("com.osdos.arcade");

// games.json's layout: of one of another, only the sets MAME had no machine
// of are read, kept apart as every set is asked about again (2: each
// machine's source file, for its system; 3: its screen's size, for its
// picture on a tube; 4: its difficulty's DIP switch, for its options; 5: its
// screen's refresh rate and how many screens it has, for a video mode of its
// own).
constexpr int kCacheVersion = 5;

// The most favourites the list keeps, as EntryOptions adds them.
constexpr int kMostFavorites = 100;

// The most credits a game is started with, as most games show at most 9.
constexpr int kMaxCredits = 9;
// FinalBurn Neo's credits (feedCoins()): RetroArch's log read this often
// until the game runs, for at most kCoinWaitMs; then a message to its
// network RetroPad this often, more than a frame's worth a second, as it
// reads one a frame.
constexpr int kCoinLogMs = 250;
constexpr int kCoinWaitMs = 60000;
constexpr int kCoinTickMs = 16;

// MAME asked about this many sets at a time: a short enough command line, and
// what it says comes in batches.
constexpr int kBatch = 300;
// A batch MAME hasn't answered in this long is given up on.
constexpr int kScanTimeoutMs = 120000;

// MAME's exit codes (src/emu/main.h): those of a game MAME never ran. Not
// 3, its fatal error, which a game may hit after an hour of play.
constexpr int kFailedValidity = 1;
constexpr int kMissingFiles = 2;
constexpr int kDeviceError = 4;
constexpr int kNoSuchSystem = 5;
constexpr int kInvalidConfig = 6;

// The last line of a game's notice whose set lacks files, where no other
// engine plays it.
const QString kCheckRoms = QStringLiteral("\nSettings → Arcade → Check ROMs finds every game that lacks files");

// Settings → Arcade → Relay Server's choices, by RetroArch's names.
const QHash<QString, QString> kRelays = {
    { QStringLiteral("New York"), QStringLiteral("nyc") },
    { QStringLiteral("Madrid"), QStringLiteral("madrid") },
    { QStringLiteral("São Paulo"), QStringLiteral("saopaulo") },
    { QStringLiteral("Singapore"), QStringLiteral("singapore") },
    { QStringLiteral("Chuncheon"), QStringLiteral("chuncheon") },
};

// How long the lobby is waited for.
constexpr int kLobbyTimeoutMs = 15000;
constexpr qint64 kLobbyMaxBytes = 4 * 1024 * 1024;
// A recomp engine's lobby: recompnet::kMostMatches of a few hundred bytes.
constexpr qint64 kRecompLobbyMaxBytes = 1024 * 1024;
// How often what MAME has said so far is written to games.json during a scan.
constexpr int kCacheSaveMs = 30000;
// How long our own RetroArch, or the copy of the app asking our core, is
// given to say its version: a core is tens of megabytes to load on a Pi.
constexpr int kVersionReadMs = 10000;
// Over the network, how often RetroArch's log is read as the game goes on, and
// for how long hosting online: a port it can't take it says at once, and a
// client it turns away or that leaves ends nothing. Joining, it is read for as
// long as the game goes on, as the host may leave at any time; hosting on the
// local network too, as a client that leaves frees its ports
// (LanRooms::clientLeft()).
constexpr int kNetplayWatchMs = 500;
constexpr int kNetplayWatchFor = 60000;

// catver.ini, the games' genres, as progettosnaps publishes it with each MAME:
// downloaded into <data>/arcade when neither folder has one (it may not be
// handed out with OSD/OS, so it comes to each machine from its author's own
// place). Some megabytes; an hour before a server that hasn't it is asked
// again (sooner where the network failed: m_genresAgain).
const QUrl kGenresUrl(QStringLiteral(
    "https://raw.githubusercontent.com/AntoPISA/MAME_SupportFiles/main/catver.ini/catver.ini"));
constexpr int kGenresTimeoutMs = 60000;
constexpr qint64 kGenresMaxBytes = 16 * 1024 * 1024;
constexpr int kGenresRetrySeconds = 3600;

// MAME's download for this machine, or a test's archive (setMameArchive()).
ProgramInstaller::Source mameSource(const QString &dataRoot, const QUrl &archive, const QString &sha256) {
    ProgramInstaller::Source source = ProgramInstaller::mame(dataRoot);
    if (!archive.isEmpty()) {
        source.archive = archive;
        source.available = true;
    }
    if (!sha256.isEmpty())
        source.sha256 = sha256;
    return source;
}

// Folders beside the games that aren't games: the BIOS sets' (on MAME's
// rompath too), the samples' (its samplepath) and the games' pictures, the
// screenshots and the title screens.
const QStringList kNotSets = { QStringLiteral("bios"), QStringLiteral("samples"), QStringLiteral("snap"),
                               QStringLiteral("titles") };

// The folders MAME writes what it keeps of the games in, by the option that
// names each: all in <data>/arcade, whatever MAME's own settings say.
constexpr std::pair<const char *, const char *> kOutputs[] = {
    { "-cfg_directory", "cfg" },           // its settings, the buttons
    { "-nvram_directory", "nvram" },       // the games' NVRAM
    { "-input_directory", "inp" },         // input recordings
    { "-state_directory", "sta" },         // save states
    { "-snapshot_directory", "snap" },     // snapshots and videos
    { "-diff_directory", "diff" },         // what a game writes to its hard disk
};

// The places games are under: the Arcade screen's filters by genre, players,
// decade and publisher (the tree's maker), each kind under its heading in
// Menu Filters, and the tree's folders by players, decade and maker.
constexpr std::pair<const char *, const char *> kKinds[] = {
    { "genres", "Genres" }, { "players", "Players" }, { "years", "Years" }, { "makers", "Publishers" },
};
const char *const kFolderKinds[] = { "players", "years", "makers" };
// The lists among the filters, before the places (the tree has the first
// two), and Not Recognized after, which the tree has too.
constexpr std::pair<const char *, const char *> kLists[] = {
    { "favorites", "Favorites" }, { "recent", "Recently Played" }, { "achievements", "RetroAchievements" },
    { "netplay", "Playable Online" }, { "vertical", "Vertical Games" },
};
constexpr std::pair<const char *, const char *> kUnknown = { "unknown", "Not Recognized" };
// The lists kept here, Favorites and Recently Played, which the Arcade
// screen has with or without a game on them; the others are made of what
// each game is (madeSets()), and come with a game on them.
bool ownList(QLatin1String id) {
    return id == QLatin1String("favorites") || id == QLatin1String("recent");
}

// What a filter says in its list's place while it has no game: its line,
// and the detail for the help line.
QVariantMap filterSays(const QString &name, const QString &detail) {
    return { { QStringLiteral("name"), name }, { QStringLiteral("detail"), detail } };
}

// A kind's places in the order they are listed, with what each is called:
// players by number, decades in order with the years unknown last, the rest
// by name.
QList<std::pair<QString, QString>> sortPlaces(const QString &kind, QStringList places) {
    if (kind == QLatin1String("players")) {
        std::sort(places.begin(), places.end(),
                  [](const QString &a, const QString &b) { return a.toInt() < b.toInt(); });
    } else if (kind == QLatin1String("years")) {
        std::sort(places.begin(), places.end(), [](const QString &a, const QString &b) {
            // The years without a decade last.
            if ((a == QLatin1String("unknown")) != (b == QLatin1String("unknown")))
                return b == QLatin1String("unknown");
            return a < b;
        });
    } else {
        std::sort(places.begin(), places.end(),
                  [](const QString &a, const QString &b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    }
    QList<std::pair<QString, QString>> sorted;
    for (const QString &place : std::as_const(places)) {
        QString name = place;
        if (kind == QLatin1String("players"))
            name = place == QLatin1String("1") ? QStringLiteral("1 Player") : place + QStringLiteral(" Players");
        else if (kind == QLatin1String("years") && place == QLatin1String("unknown"))
            name = QStringLiteral("Year Unknown");
        sorted.append({ place, name });
    }
    return sorted;
}

// Whether Menu Filters shows a filter it hasn't had turned on or off: all
// but a publisher's, as a full set has hundreds.
bool shownByDefault(const QString &filter) {
    return !filter.startsWith(QLatin1String("makers/"));
}

using arcadehttp::requestFor;
using arcadehttp::limitReply;
using arcadehttp::tooBig;

// A publisher's filter under the company the name is one of, as the filters
// are made now: "makers/Nintendo of America" → "makers/Nintendo".
QString makerFilter(const QString &filter) {
    return QStringLiteral("makers/") + mame::makerOf(filter.mid(7));
}

bool isOn(const QVariant &value, bool fallback) {
    if (!value.isValid() || value.isNull())
        return fallback;
    if (value.typeId() == QMetaType::Bool)
        return value.toBool();
    return value.toString().compare(QLatin1String("ON"), Qt::CaseInsensitive) == 0;
}

QVariantMap folder(const QString &name, const QString &path) {
    return { { QStringLiteral("name"), name }, { QStringLiteral("path"), path },
             { QStringLiteral("isFolder"), true } };
}

// A file as it is now, to tell when it has changed: its path, then
// mame::stampOf()'s size and time. A file in the AppImage (FinalBurn Neo's
// core and list) by the image and its place in it (appimage::stablePath()):
// the image is mounted at a new path each run, and its files' versions and
// the ROM check's FinalBurn Neo results, kept by stamp, would not be found.
QString fileStamp(const QFileInfo &file) {
    return appimage::stablePath(file.canonicalFilePath()) + QLatin1Char(':') + mame::stampOf(file);
}

QVariantMap filter(const QString &id, const QString &name, qsizetype count) {
    return { { QStringLiteral("id"), id }, { QStringLiteral("name"), name },
             { QStringLiteral("count"), static_cast<int>(count) } };
}

// The filters of rooms (filterRooms()), where a game is once for each room
// that hosts it, and their sets, a room's at its place.
bool isRoomFilter(const QString &filter) {
    return filter == QLatin1String("online") || filter == QLatin1String("lan") || filter == QLatin1String("lobby");
}
QStringList roomSets(const QVariantList &rooms) {
    QStringList sets;
    sets.reserve(rooms.size());
    for (const QVariant &room : rooms)
        sets << room.toMap().value(QStringLiteral("set")).toString();
    return sets;
}

// A name, or what is typed, as a search reads it: in lower case, without
// its accents, of letters and digits alone, its words a space apart:
// "Pac-Man" is "pacman", "Street Fighter II: The World Warrior" "street
// fighter ii the world warrior".
QString searchable(const QString &text) {
    const QString folded = text.normalized(QString::NormalizationForm_KD).toCaseFolded();
    QString made;
    made.reserve(folded.size());
    bool apart = false;
    for (const QChar c : folded) {
        if (c.isLetterOrNumber()) {
            if (apart && !made.isEmpty())
                made += QLatin1Char(' ');
            apart = false;
            made += c;
        } else if (c.isSpace()) {
            apart = true;
        }
    }
    return made;
}

// A room's version against ours: "same", "other", or "unknown" where either
// isn't known. A core's whole, as RetroArch itself matches them when it
// connects; RetroArch's by its numbers (1.20 is 1.20.0).
QString coreMatch(const QString &theirs, const QString &ours) {
    return theirs.isEmpty() || ours.isEmpty() ? QStringLiteral("unknown")
           : theirs == ours                   ? QStringLiteral("same")
                                              : QStringLiteral("other");
}
QString retroarchMatch(const QString &theirs, const QString &ours) {
    const QVersionNumber a = QVersionNumber::fromString(theirs).normalized();
    const QVersionNumber b = QVersionNumber::fromString(ours).normalized();
    return a.isNull() || b.isNull() ? QStringLiteral("unknown") : a == b ? QStringLiteral("same") : QStringLiteral("other");
}

// What a game started in RetroArch and a room that can't be joined say
// alike: the core it would play on not here (OSD/OS's own for the local
// network, TAD reComp's, or FinalBurn Neo's), a set FinalBurn Neo has no
// game of, and a folder of files, which it doesn't play.
QString noCoreReason(libretro::Core core) {
    switch (core) {
    case libretro::Core::Lan:
        return QStringLiteral("This OSD/OS has no core of its own for the local network: OSD/OS's packages bring it");
    case libretro::Core::Tad:
        return QStringLiteral("TAD reComp is not installed: OSD/OS's packages bring it with RetroArch");
    case libretro::Core::FbNeo:
        break;
    }
    return QStringLiteral("FinalBurn Neo is not installed: Settings → Arcade → FinalBurn Neo");
}
QString noFbneoGameReason(const QString &set) {
    return QStringLiteral("FinalBurn Neo has no game called %1").arg(set);
}
QString fbneoFolderReason() {
    return QStringLiteral("FinalBurn Neo plays a game's zip or 7z, not a folder");
}
QString tadZipReason() {
    return QStringLiteral("TAD reComp plays a game's zip, not a 7z or a folder");
}

// A version as a program and a tag say it, "v2.1.0" and "2.1.0" alike.
QString bareVersion(const QString &version) {
    const QString trimmed = version.trimmed();
    return trimmed.startsWith(QLatin1Char('v'), Qt::CaseInsensitive) ? trimmed.mid(1) : trimmed;
}

// The mark of a room of RetroArch's in Online Games and LAN Games, beside a
// recomp engine's (recomp::Project::tag).
constexpr const char *kRetroArchTag = "RA";

// The pads as the menus know them, for a game's SDL (MAME's, RetroArch's):
// the controller database OSD/OS reads, a pad's buttons by their places, as
// InputManager has them, and every pad's mapping as OSD/OS's own SDL has it
// (controllers::padMappings()), so that the game's SDL, of another version or
// on another system, with another database, knows each pad as the menus do
// and numbers its buttons as the binds written for it do: each of a player's
// Arcade Buttons is the same button in the game.
QList<QPair<QString, QString>> padEnvironment(const QString &dataRoot) {
    QList<QPair<QString, QString>> environment{
        { QStringLiteral("SDL_GAMECONTROLLER_USE_BUTTON_LABELS"), QStringLiteral("0") } };
    const QString mappings = dataRoot + QStringLiteral("/gamecontrollerdb.txt");
    if (QFileInfo::exists(mappings))
        environment << qMakePair(QStringLiteral("SDL_GAMECONTROLLERCONFIG_FILE"), mappings);
    // After any mappings OSD/OS's own environment carries, which its SDL
    // read too, so a pad plugged in during the game has them as well.
    QStringList lines = controllers::padMappings();
    const QString own = qEnvironmentVariable("SDL_GAMECONTROLLERCONFIG");
    if (!own.isEmpty())
        lines.prepend(own);
    if (!lines.isEmpty())
        environment << qMakePair(QStringLiteral("SDL_GAMECONTROLLERCONFIG"), lines.join(QLatin1Char('\n')));
    // The players' pads first, in the players' order, so that the game
    // numbers them as the players are numbered, two pads of one model
    // included (controllers::playerJoystickDevices()); not over one the
    // system's environment names already.
    const QString devices = controllers::playerJoystickDevices();
    if (!devices.isEmpty() && qEnvironmentVariableIsEmpty("SDL_JOYSTICK_DEVICE"))
        environment << qMakePair(QStringLiteral("SDL_JOYSTICK_DEVICE"), devices);
    return environment;
}

} // namespace

static QString roomName(const QVariantMap &room);

ArcadeBackend::ArcadeBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                             DisplayHandoff *handoff, QObject *parent)
    : QObject(parent), m_appRoot(appRoot), m_dataRoot(dataRoot),
      m_home(dataRoot + QStringLiteral("/arcade")), m_appCore(appCore)
{
    // The filters may hold other games: RetroAchievements' and Playable
    // Online's made again when next asked for, before the screen asks.
    connect(this, &ArcadeBackend::gamesChanged, this, [this] { m_madeSets.clear(); });
    // Another game may need MAME, or none any more: an engine chosen for
    // one, a recomp engine's check of the folder done.
    connect(this, &ArcadeBackend::gamesChanged, this, [this] {
        if (m_listed && !m_reading)
            tellProblem();
    });
    m_handoff = handoff;
    m_launcher = new ScriptLauncher(m_appRoot, m_dataRoot, handoff, this);
    m_romCheck = new RomCheck(this);
    connect(m_romCheck, &RomCheck::progressChanged, this, &ArcadeBackend::romCheckChanged);
    connect(m_romCheck, &RomCheck::done, this, &ArcadeBackend::romCheckDone);
    m_launcher->setHandoffOwner(QLatin1String(kHandoffOwner));
    m_gameSystem = new GameSystem(m_appCore, this);
    connect(m_launcher, &ScriptLauncher::runningChanged, this, &ArcadeBackend::runningChanged);
    connect(m_launcher, &ScriptLauncher::finished, this, [this](int exitCode, const QString &launcherReason) {
        // A game may have left a snapshot of its own: read, not looked at,
        // at the next opening.
        markChanged();
        QString reason = launcherReason;
        // Ended by leaveGame(): as by the game's own way back.
        if (std::exchange(m_leaving, false) && reason == QLatin1String("stopped"))
            reason = QStringLiteral("ok");
        QString notice;
        bool refused = false;
        m_netplayWatch->stop();
        m_padHold->stop();
        stopCoins();
        if (m_playingEngine == QLatin1String("fbneo") || m_playingEngine == QLatin1String("tadrecomp")) {
            const libretro::Run run = libretro::readLog(retroarchHome() + QStringLiteral("/last.log"),
                                                        libretro::hosts(m_playingNetplay), m_playingCore);
            m_account->takeRun(run);
            // Over the network: how it went, as RetroArch's log says, in a
            // line of the app's own log, which Save Logs carries.
            if (m_playingNetplay != libretro::Launch::Netplay::None)
                qInfo("arcade: network game: %s", qPrintable(networkGameLine(run.netplay)));
            // FinalBurn Neo (or TAD reComp) shows its own error for a game it
            // can't start, and RetroArch goes on: a game is one it started, as its log
            // says (a log there to say so). Over the network, one RetroArch
            // couldn't host or join and went on with alone (stopped by
            // watchNetplay(), or played out) isn't the game asked for.
            const bool alone = m_playingNetplay != libretro::Launch::Netplay::None && !run.netplayFailure.isEmpty();
            if ((reason == QLatin1String("ok") && run.logged && !run.started)
                || (alone && reason != QLatin1String("failed_to_start")))
                reason = QStringLiteral("failed");
            notice = fbneoNotice(exitCode, reason, run);
            // Stopped by watchNetplay(), RetroArch may die of the signal,
            // which the launcher counts a crash: not a game played either.
            refused = reason == QLatin1String("failed_to_start")
                      || (reason == QLatin1String("failed") && (alone || (!m_launcher->lastRunCrashed() && !run.started)));
        } else if (const RecompEngine *engine = recompOf(m_playingEngine)) {
            engine->installer->release();
            // Hosted on the local network: announced no more, from now on
            // answered for by no one.
            m_lan->stopAnnouncing();
            // Ended by the hold of Coin and Start: as from its menu's Quit.
            if (std::exchange(m_recompLeaving, false) && reason == QLatin1String("stopped"))
                reason = QStringLiteral("ok");
            notice = recompNotice(*engine, exitCode, reason);
            // Over the network: how it was played and for how long, as a
            // game of RetroArch's has it, in the app's log.
            if (const std::optional<recompnet::Way> way = std::exchange(m_playingRecompNet, std::nullopt)) {
                static const char *const kHow[] = { "hosted online, in its lobby", "hosted online, by its code",
                                                    "joined online",  "watched online",
                                                    "hosted on the LAN", "joined on the LAN",
                                                    "watched on the LAN" };
                const qint64 seconds = (m_playClock.elapsed() + 500) / 1000;
                qInfo("arcade: network game: %s, %s in %s, %lld min %lld s; %s", qPrintable(m_playing),
                      kHow[int(*way)], qPrintable(engine->project.name), seconds / 60, seconds % 60,
                      qPrintable(reason));
            }
            // The time it ran counts as played, unless it never ran: it
            // couldn't start, or refused the set or its arguments (exit 1
            // or 2, before its first frame).
            refused = reason == QLatin1String("failed_to_start")
                      || (reason == QLatin1String("failed") && !m_launcher->lastRunCrashed()
                          && (exitCode == 1 || exitCode == 2));
        } else {
            notice = noticeFor(exitCode, reason);
            // The time it ran counts as played, unless MAME refused the game
            // (files missing, no such game, its settings wrong, a device it
            // couldn't have, a check it failed) or never ran.
            refused = reason == QLatin1String("failed_to_start")
                      || (reason == QLatin1String("failed") && !m_launcher->lastRunCrashed()
                          && (exitCode == kFailedValidity || exitCode == kMissingFiles
                              || exitCode == kDeviceError || exitCode == kNoSuchSystem
                              || exitCode == kInvalidConfig));
        }
        // What the system did for the game put back, and said should the Pi
        // have run short of power or slowed down meanwhile.
        notice = GameSystem::joined(notice, m_gameSystem->ended());
        // A mode of the game's own asked for, and the Raspberry Pi's output
        // found not to take one: said once, after a game with nothing else
        // to say. Auto's engine for a game may be another now
        // (recompDraws()).
        if (!m_modesIgnoredTold && notice.isEmpty() && m_handoff && m_handoff->modesIgnored()) {
            m_modesIgnoredTold = true;
            notice = QStringLiteral("This Raspberry Pi keeps its display output's mode: Game's Own Mode does nothing on it");
            emit gamesChanged();
        }
        if (!notice.isEmpty())
            qWarning("[Arcade] %s: %s", qPrintable(m_playing), qPrintable(notice));
        if (!refused && !m_playing.isEmpty())
            addPlayTime(m_playing, (m_playClock.elapsed() + 500) / 1000);
        // Its achievements as the game left them, when next shown.
        if (!m_playing.isEmpty())
            m_retroAchievements->forgetAchievements(m_sets.value(m_playing));
        // A snapshot taken in the game (F12) is its picture now.
        if (!m_playing.isEmpty())
            m_pictures->gameEnded(m_playing);
        // Over the network: no more ports given, nor its files sent, and
        // this machine's ports given back to the host that gave them.
        stopLanFiles();
        m_lan->stopClaims();
        m_lan->releaseClaimed();
        m_playing.clear();
        emit finished(exitCode, reason, notice);
        resumeMame();
        // Not raised beside the game, as it started.
        QTimer::singleShot(0, this, &ArcadeBackend::raiseRecomps);
        QTimer::singleShot(0, this, &ArcadeBackend::raiseOwnDownloads);
    });
    // A recomp game's way back: Coin and Start held, which asks its program
    // to close, as its menu's Quit does (SIGTERM, which its SDL turns into
    // a quit). In MAME and RetroArch the two end a game by themselves, and
    // held on they end one that no longer answers.
    m_padHold = new PadHold(this);
    connect(m_padHold, &PadHold::held, this, [this] {
        if (m_playing.isEmpty() || !m_launcher->isRunning())
            return;
        qInfo("[Arcade] Coin and Start held: ending %s in %s", qPrintable(m_playing),
              qPrintable(engineName(m_playingEngine)));
        if (recompOf(m_playingEngine))
            m_recompLeaving = true;
        else
            m_leaving = true;
        m_launcher->requestStop();
    });
    // A recomp game hosted on the local network: announced as under way once
    // its program says its match is on, and as waiting for players once it
    // says so again (its "online: " lines).
    connect(m_launcher, &ScriptLauncher::outputChanged, this, [this] {
        if (m_playingRecompNet != recompnet::Way::LanHost || !m_lan->announcing())
            return;
        if (const std::optional<bool> playing = recompnet::matchUnderWay(m_launcher->outputText()))
            m_lan->setAnnouncedPlaying(*playing);
    });
    m_netplayWatch = new QTimer(this);
    m_netplayWatch->setInterval(kNetplayWatchMs);
    connect(m_netplayWatch, &QTimer::timeout, this, &ArcadeBackend::watchNetplay);
    m_coinFeed = new QTimer(this);
    m_coinFeed->setTimerType(Qt::PreciseTimer);
    connect(m_coinFeed, &QTimer::timeout, this, &ArcadeBackend::feedCoins);
    m_coinSocket = new QUdpSocket(this);

    m_watcher = new QFutureWatcher<Read>(this);
    connect(m_watcher, &QFutureWatcherBase::finished, this, &ArcadeBackend::onRead);
    m_pictureSaves.setMaxThreadCount(1);

    m_installer = new FbneoInstaller(m_dataRoot, this);
    connect(m_installer, &FbneoInstaller::progressChanged, this, &ArcadeBackend::fbneoProgressChanged);
    connect(m_installer, &FbneoInstaller::finished, this, [this](bool ok, const QString &message) {
        forgetPrograms();
        m_fbneoMessage = message;
        // Downloaded over the package's core: the user chose libretro's
        // newest, which plays from now on (libretro::latestChosen()).
        if (ok && QFileInfo::exists(libretro::packagedCore())) {
            QFile marker(libretro::latestChosenMarker(m_dataRoot));
            if (!marker.open(QIODevice::WriteOnly | QIODevice::Truncate))
                qWarning("[Arcade] %s could not be written: %s", qPrintable(marker.fileName()),
                         qPrintable(marker.errorString()));
        }
        // Its list read with the folder, now that it has changed.
        if (ok)
            refresh();
        emit fbneoChanged();
    });
    // What downloads stopped by the app closing left, before any starts.
    for (const ProgramInstaller::Source &source : { ProgramInstaller::retroarch(m_dataRoot), ProgramInstaller::mame(m_dataRoot) })
        ProgramInstaller::removeLeftovers(source.target, source.archive);
    m_retroarchInstaller = new ProgramInstaller(this);
    connect(m_retroarchInstaller, &ProgramInstaller::progressChanged, this, &ArcadeBackend::fbneoProgressChanged);
    connect(m_retroarchInstaller, &ProgramInstaller::finished, this, [this](bool ok, const QString &message) {
        forgetPrograms();
        m_retroarchMessage = raiseEnded(m_retroarchRaise, ok, *m_retroarchInstaller, QStringLiteral("RetroArch"),
                                        ProgramInstaller::retroarch(m_dataRoot).version, message);
        // The games read again with RetroArch there: FinalBurn Neo's play
        // now, and its version is asked as they are listed.
        if (ok)
            refresh();
        emit fbneoChanged();
    });
    m_mameInstaller = new ProgramInstaller(this);
    connect(m_mameInstaller, &ProgramInstaller::progressChanged, this, &ArcadeBackend::mameProgressChanged);
    connect(m_mameInstaller, &ProgramInstaller::finished, this, [this](bool ok, const QString &message) {
        forgetPrograms();
        m_mameMessage = raiseEnded(m_mameRaise, ok, *m_mameInstaller, QStringLiteral("MAME"),
                                   ProgramInstaller::mame(m_dataRoot).version, message);
        // The games read again with MAME there, which is asked about every
        // set, as it is another MAME: the sets the batch stopped for the
        // download had still to ask the one before about go with it, or
        // they would stand for an asking that never comes (scanning() for
        // good, the filters empty). A batch stopped for a download that
        // failed is asked again (downloadMame()).
        if (ok) {
            if (!m_scan)
                m_toAsk.clear();
            refresh();
        }
        resumeMame();
        emit mameChanged();
    });
    m_genresAgain = new QTimer(this);
    m_genresAgain->setSingleShot(true);
    connect(m_genresAgain, &QTimer::timeout, this, &ArcadeBackend::downloadGenres);
    m_screenFree = new QTimer(this);
    m_screenFree->setSingleShot(true);
    m_screenFree->setInterval(kScreenFreeMs);
    connect(m_screenFree, &QTimer::timeout, this, [this] { followScreen(false); });
    m_raiseRetry = new QTimer(this);
    m_raiseRetry->setSingleShot(true);
    connect(m_raiseRetry, &QTimer::timeout, this, &ArcadeBackend::raiseRecomps);
    connect(m_raiseRetry, &QTimer::timeout, this, [this] {
        m_retroarchRaise.waits = m_mameRaise.waits = false;
        raiseOwnDownloads();
    });
    // The recomp engines, their projects as the app lists them, each
    // release for this machine as its project names it.
    m_recompOs = recomp::thisOs();
    m_recompArch = QSysInfo::currentCpuArchitecture();
    {
        const QString file = m_appRoot + QStringLiteral("/modules/arcade/recomp-projects.json");
        QString why;
        const QList<recomp::Project> projects = recomp::readProjects(file, &why);
        if (!why.isEmpty() && QFileInfo::exists(file))
            qWarning("[Arcade] The recomp engines' projects: %s", qPrintable(why));
        for (const recomp::Project &project : projects) {
            auto engine = std::make_unique<RecompEngine>();
            engine->project = project;
            // Its service, whose lobby Online Games reads; a stand-in's
            // (OSDOS_CPS2RECOMP_ONLINE_URL), as the lobby's
            // (OSDOS_LOBBY_URL).
            engine->service = legacy::env(QByteArray(project.pins.toLatin1() + "_ONLINE_URL").constData(),
                                          project.online);
            const ProgramInstaller::Source source = ProgramInstaller::recomp(project, m_dataRoot, recompSystem());
            ProgramInstaller::removeLeftovers(source.target, source.archive);
            recomp::removeUnpacked(recompFolder(*engine));
            engine->installer = new ProgramInstaller(this);
            connect(engine->installer, &ProgramInstaller::progressChanged, this, &ArcadeBackend::recompProgressChanged);
            connect(engine->installer, &ProgramInstaller::finished, this,
                    [this, id = project.id](bool ok, const QString &message) {
                RecompEngine *engine = recompOf(id);
                forgetPrograms();
                const bool raising = std::exchange(engine->raising, false);
                // Stopped, the engine turned off meanwhile (turnRecomp()).
                const bool canceled = !ok && message.isEmpty();
                // A raise that failed, which nobody asked for: the log says
                // why, not the engine's row (nor an error on its games)
                // while the version before plays, and it is tried again at
                // the next chance (raiseRecomps()). One turned on and not
                // here says why it isn't.
                if (raising && !ok && !canceled) {
                    qWarning("[Arcade] %s not raised to %s: %s", qPrintable(engine->project.name),
                             qPrintable(engine->project.version), qPrintable(message));
                    // Given up on, its row says why it is still the version
                    // before, or not here at all.
                    const bool over = raiseGivenUp(engine->raiseFailures, *engine->installer);
                    if (recompInstalled(id))
                        engine->message = !over ? QString()
                                                : QStringLiteral("Not updated to %1: %2").arg(engine->project.version, message);
                    else
                        engine->message = over ? message : message + QStringLiteral(" • It is tried again by itself in a while");
                    engine->notice = false;
                } else {
                    engine->message = message;
                    engine->notice = ok;
                }
                // In use at once: the games read again, their sets checked
                // for it.
                if (ok) {
                    m_raiseRetryMs = m_raiseRetryFirstMs;
                    const QString folder = recompFolder(*engine);
                    qInfo("[Arcade] %s %s installed in %s", qPrintable(engine->project.name),
                          qPrintable(recomp::installedVersion(engine->project, folder, recompSystem())),
                          qPrintable(folder));
                    invalidate();
                    refresh();
                    emit gamesChanged();
                }
                emit recompChanged();
                // The next engine's, which waited for this one.
                startWaitingRecomp();
            });
            m_recomps.push_back(std::move(engine));
        }
    }

    m_retroAchievements = new RetroAchievements(m_home, RetroAchievements::kApi, RetroAchievements::kMedia, this);
    // The RetroAchievements account (its key the Web API is read with); its
    // sign-in is checked with RetroArch, never beside a game (running()).
    m_account = new RetroAchievementsAccount(m_home, m_retroAchievements, [this] { return retroarchPath(); },
                                             [this] { return running(); }, this);
    connect(m_account, &RetroAchievementsAccount::changed, this, &ArcadeBackend::achievementsChanged);
    // The RetroAchievements filter comes or goes with the key.
    connect(m_account, &RetroAchievementsAccount::keyChanged, this, &ArcadeBackend::gamesChanged);
    connect(m_retroAchievements, &RetroAchievements::boardReady, this, [this](const QString &fileName) {
        emit leaderboardReady(QFileInfo(fileName).completeBaseName().toLower());
    });
    connect(m_retroAchievements, &RetroAchievements::achievementsReady, this, [this](const QString &fileName) {
        emit gameAchievementsReady(QFileInfo(fileName).completeBaseName().toLower());
    });
    // The games' pictures; progetto-SNAPS', through ArcadeDB
    // (OSDOS_ARCADEDB_URL names another service; "" none, in tests).
    m_arcadeDb = new ArcadeDb(QUrl(legacy::env("ARCADEDB_URL", ArcadeDb::kService.toString())), this);
    m_pictures = new ArcadePictures(m_home, this, m_retroAchievements, m_arcadeDb, &m_pictureSaves, this);
    connect(m_pictures, &ArcadePictures::picturesChanged, this, &ArcadeBackend::picturesChanged);
    connect(m_pictures, &ArcadePictures::progressChanged, this, &ArcadeBackend::picturesProgressChanged);
    connect(m_pictures, &ArcadePictures::badgesReady, this, &ArcadeBackend::badgesReady);
    // Its list of games read again: the RetroAchievements filter's games (and
    // the pictures of the games it had none of, ArcadePictures).
    connect(m_retroAchievements, &RetroAchievements::listRead, this, &ArcadeBackend::gamesChanged);
    // The trophy among the status icons is the account's.
    connect(this, &ArcadeBackend::achievementsChanged, this, &ArcadeBackend::statusIconsChanged);
    m_genresUrl = QUrl(legacy::env("GENRES_URL", kGenresUrl.toString()));
    m_lobbyUrl = QUrl(legacy::env("LOBBY_URL", m_lobbyUrl.toString()));
    m_coreInfoCommand = { QCoreApplication::applicationFilePath(), QStringLiteral("--core-info") };
    m_versionReadMs = kVersionReadMs;
    // LAN Play: the rooms the network answered with listed again, as they
    // may be other than they were; a join's ports, once its host has said
    // them (or hasn't).
    m_lan = new LanRooms(this);
    connect(m_lan, &LanRooms::roomsRead, this, [this] {
        askLanGames();
        emit lanRoomsChanged();
        showLanRooms();
    });
    connect(m_lan, &LanRooms::portsAnswered, this, &ArcadeBackend::startPendingJoin);
    // Its games' files: a game hosted here sent to those who haven't it, and
    // one hosted there had from its host.
    m_lanFiles = new LanFileServer(this);
    m_lanFetch = new LanFetch(this);
    connect(m_lanFetch, &LanFetch::answered, this, &ArcadeBackend::takeLanOffer);
    connect(m_lanFetch, &LanFetch::progressChanged, this, [this] {
        // A few times a second, not with each piece of it.
        if (m_lanGetSaid.isValid() && m_lanGetSaid.elapsed() < 200)
            return;
        m_lanGetSaid.start();
        emit lanGameProgressChanged();
    });
    connect(m_lanFetch, &LanFetch::finished, this, &ArcadeBackend::onLanFetched);
    connect(this, &ArcadeBackend::recompChanged, this, &ArcadeBackend::checkLanGame);
    // And its engine's.
    connect(this, &ArcadeBackend::recompChanged, this, &ArcadeBackend::onLanEngine);
    connect(this, &ArcadeBackend::fbneoChanged, this, &ArcadeBackend::onLanEngine);
    const auto engineProgress = [this] {
        if (m_lanGet && m_lanGet->state == QLatin1String("engine"))
            emit lanGameProgressChanged();
    };
    connect(this, &ArcadeBackend::recompProgressChanged, this, engineProgress);
    connect(this, &ArcadeBackend::fbneoProgressChanged, this, engineProgress);

    m_scanTimer = new QTimer(this);
    m_scanTimer->setSingleShot(true);
    m_scanTimer->setInterval(kScanTimeoutMs);
    connect(m_scanTimer, &QTimer::timeout, this, [this] {
        if (!m_scan)
            return;
        qWarning("[Arcade] MAME did not list the games within %d s", kScanTimeoutMs / 1000);
        m_scan->kill();
    });

    // The module's settings as they stand. games.json waits for the list to
    // open (refresh()): with a full set of MAME's games it is megabytes.
    for (const char *key : { "games_directory", "hide_bootlegs", "hide_incomplete", "regions", "high_scores", "video",
                             "screen_shape",
                             "integer_scale", "game_picture", "vertical_monitor", "difficulties", "monitors",
                             "menu_filters", "online_high_scores", "online_play", "engines", "recomp_on", "recomp_menu",
                             "online_name", "relay_server", "lan_play", "lan_share", "lan_sync", "recomp_input_delay", "pictures_source",
                             "frame_buffers", "sound_buffer", "show_ping", "mame_vsync", "show_stats",
                             "own_video_mode" }) {
        const QString k = QLatin1String(key);
        applySetting(k, m_appCore ? m_appCore->get_setting(kModuleId, k) : QVariant());
    }
    // Game's Own Mode saved as the toggle it was (0.0.60's) is saved again as
    // the choice it became.
    if (m_appCore && m_appCore->get_setting(kModuleId, QStringLiteral("own_video_mode")).typeId() == QMetaType::Bool)
        m_appCore->save_setting(kModuleId, QStringLiteral("own_video_mode"),
                                m_ownMode == OwnModes::On ? QStringLiteral("On") : QStringLiteral("Auto"));
    // A Start Filter saved under one of catver.ini's own genres (0.0.9's:
    // Fighter, Driving) is saved again as the genre it became, and one saved
    // under a company's other name (Nintendo of America) as the company.
    if (m_appCore) {
        const QString start = m_appCore->get_setting(kModuleId, QStringLiteral("start_filter")).toString();
        const QString moved = start.startsWith(QLatin1String("genres/"))
                                  ? QStringLiteral("genres/") + mame::genreOf(start.mid(7))
                              : start.startsWith(QLatin1String("makers/")) ? makerFilter(start)
                                                                          : start;
        if (moved != start)
            m_appCore->save_setting(kModuleId, QStringLiteral("start_filter"), moved);
        // Menu Filters' publishers likewise: a company on where any of its
        // names was.
        QVariantMap filters;
        bool changed = false;
        for (auto it = m_menuFilters.constBegin(); it != m_menuFilters.constEnd(); ++it) {
            const QString filter = it.key().startsWith(QLatin1String("makers/")) ? makerFilter(it.key()) : it.key();
            changed = changed || filter != it.key();
            if (filter == QLatin1String("makers/"))
                continue;
            if (!filters.contains(filter) || isOn(it.value(), false))
                filters.insert(filter, it.value());
        }
        if (changed) {
            m_appCore->save_setting(kModuleId, QStringLiteral("menu_filters"), filters);
            m_menuFilters = filters;
        }
    }

    // Play at Startup shows the app's startup favourite, whichever screen
    // set it (a game's options, Settings' own Play at Startup).
    if (m_appCore) {
        connect(m_appCore, &AppCore::appSettingChanged, this, [this](const QString &key) {
            if (key == QLatin1String("startup_favorite"))
                syncStartupGame();
        });
        syncStartupGame();
    }

    // An account OSD/OS Setup brought, taken once the event loop runs; its
    // favourites once the games have been read.
    QTimer::singleShot(0, this, &ArcadeBackend::takeSetupAccount);
    QTimer::singleShot(0, this, &ArcadeBackend::afterReadTakeSetupFavorites);
    // Settings → Arcade's rows of the recomp engines, as their downloads go
    // on, and as they come and go.
    connect(this, &ArcadeBackend::recompProgressChanged, this, &ArcadeBackend::showRecompRows);
    connect(this, &ArcadeBackend::recompChanged, this, &ArcadeBackend::showRecompRows);
    // The recomp engines downloaded before, raised to this OSD/OS's
    // versions, those new in it and those turned on for it downloaded.
    QTimer::singleShot(0, this, &ArcadeBackend::raiseRecomps);
}

ArcadeBackend::~ArcadeBackend() {
    // The ports of a game still being played go back to its host, which
    // would keep them from the next machine until its own game ended: both
    // datagrams at once, as no event loop runs on for the second.
    m_lan->releaseClaimed(true);
    // The engines' programs being packed: the one under way left whole.
    if (m_packing)
        m_packing->end();
    // The pictures' records as they stand (m_pictureSaves waits for them).
    m_pictures->flushRecords();
    // The read keeps nothing of this object's: it may finish on its own.
    m_watcher->disconnect(this);
    if (m_scan) {
        m_scan->disconnect(this);
        m_scan->kill();
        m_scan->waitForFinished(1000);
    }
    // Our versions' reads: nothing of them is wanted any more.
    for (QProcess *read : { m_versionRead.data(), m_coreInfoRead.data(), m_lanCoreInfoRead.data() }) {
        if (read) {
            read->disconnect(this);
            read->kill();
            read->waitForFinished(1000);
        }
    }
}

void ArcadeBackend::onSettingChanged(const QString &moduleId, const QString &key,
                                     const QVariant &value) {
    if (moduleId != kModuleId)
        return;
    // One entry of a setting kept as a map, by its dotted key ("regions.
    // japan"), as a pasted OSD/OS Setup and a dotted save tell it: the whole
    // map read again, an entry gone going too.
    static const QStringList kMaps = { QStringLiteral("regions"), QStringLiteral("menu_filters"),
                                       QStringLiteral("difficulties"), QStringLiteral("monitors"),
                                       QStringLiteral("engines"), QStringLiteral("recomp_on"),
                                       QStringLiteral("recomp_menu") };
    const QString map = key.section(QLatin1Char('.'), 0, 0);
    const QVariantMap before = m_recompOn;
    if (map != key && kMaps.contains(map) && m_appCore)
        applySetting(map, m_appCore->get_setting(kModuleId, map));
    else
        applySetting(key, value);
    // A recomp engine turned on or off: downloaded where it isn't here, or
    // its download stopped.
    if (map == QLatin1String("recomp_on"))
        turnRecomps(before);
    if (map != key && kMaps.contains(map) && m_appCore)
        return;
    // Start Filter offers Online Games and RetroArch Lobby while Online Play
    // is on, and LAN Games while LAN Play is: its choices again, for the
    // Settings page that has them all. Online Name's row follows the name
    // typed and the network it is used on.
    if (key == QLatin1String("online_play") || key == QLatin1String("lan_play"))
        startFilterOptions();
    if (key == QLatin1String("online_name") || key == QLatin1String("lan_play"))
        onlineNameOptions();
    // The module turned on: its engines downloaded before raised, as they
    // would have been as it started.
    if (key == QLatin1String("enabled"))
        raiseRecomps();
}

void ArcadeBackend::applySetting(const QString &key, const QVariant &value) {
    forgetPrograms();
    if (key == QLatin1String("games_directory")) {
        setGamesFolder(value.toString());
    } else if (key == QLatin1String("hide_bootlegs")) {
        // The lists made again without the bootlegs and hacks, or with them
        // back (isGame()).
        m_hideBootlegs = isOn(value, false);
        invalidate();
        emit gamesChanged();
    } else if (key == QLatin1String("hide_incomplete")) {
        // The lists made again without the games Check ROMs found files
        // missing of in every engine, or with them back (isGame()).
        m_hideIncomplete = isOn(value, false);
        invalidate();
        emit gamesChanged();
    } else if (key == QLatin1String("regions")) {
        // Saved whole at every change ({ id: true or false }): the lists made
        // again without the regions turned off, or with them back.
        m_hiddenRegions.clear();
        const QVariantMap regions = value.toMap();
        for (auto it = regions.constBegin(); it != regions.constEnd(); ++it) {
            if (!it.value().toBool())
                m_hiddenRegions.insert(it.key());
        }
        invalidate();
        emit gamesChanged();
    } else if (key == QLatin1String("high_scores")) {
        m_highScores = isOn(value, true);
        emit statusIconsChanged();
    } else if (key == QLatin1String("video")) {
        // Auto leaves it to MAME (Debian's mame.ini says opengl). MAME for
        // Windows names its renderers otherwise (mame::videoOption()).
#ifdef Q_OS_WIN
        const bool windows = true;
#else
        const bool windows = false;
#endif
        m_video = mame::videoOption(value.toString(), windows);
    } else if (key == QLatin1String("screen_shape")) {
        // Auto (or nothing saved) goes by the screen (screenShape()).
        const QString shape = value.toString();
        const QString before = m_screenShape;
        m_screenShape = shape == QLatin1String("4:3") || shape == QLatin1String("16:9")
                                || shape == QLatin1String("Square Pixels") ? shape : QString();
        // Auto's engine may be another for it (recompDraws()).
        if (m_screenShape != before)
            emit gamesChanged();
    } else if (key == QLatin1String("integer_scale")) {
        // Off unless it says On or Auto: unset too.
        const QString scale = value.toString();
        m_integerScale = scale == QLatin1String("On") || scale == QLatin1String("Auto") ? scale : QStringLiteral("Off");
    } else if (key == QLatin1String("game_picture")) {
        m_fitScreen = value.toString() == QLatin1String("Fit to Screen");
    } else if (key == QLatin1String("vertical_monitor")) {
        const QString turn = value.toString();
        m_verticalMonitor = mame::isTurned(turn) ? turn : QString();
    } else if (key == QLatin1String("menu_filters")) {
        // Saved whole at every change (MultiSelectSettings.qml).
        m_menuFilters = value.toMap();
        emit gamesChanged();
    } else if (key == QLatin1String("online_high_scores")) {
        m_achievements = value.toString() == QLatin1String("RetroAchievements");
        emit gamesChanged();
        emit statusIconsChanged();
    } else if (key == QLatin1String("online_play")) {
        m_onlinePlay = value.toString() == QLatin1String("On");
        // Off: the lobby forgotten, and a read under way stopped, so that its
        // answer, however late, neither offers its rooms nor builds the
        // screens anew, and on again the lobby is read before a room is
        // offered, as LAN Play's are.
        if (!m_onlinePlay) {
            if (QNetworkReply *reply = std::exchange(m_lobbyReply, nullptr)) {
                reply->disconnect(this);
                reply->abort();
                reply->deleteLater();
            }
            m_rooms.clear();
            m_lobby.clear();
            m_roomsProblem.clear();
            m_roomsRead = false;
            // The recomp engines' lobbies likewise: nothing is asked of their
            // services with Online Play off. A code being looked up is
            // dropped, and its screen told why.
            for (const auto &engine : m_recomps)
                forgetRecompLobby(*engine);
            const bool looking = !m_codeLookup.replies.isEmpty();
            dropCodeLookup();
            if (looking)
                emit codeLookedUp(lookUpCode(QString()));
        }
        emit gamesChanged();
        emit statusIconsChanged();
    } else if (key == QLatin1String("difficulties")) {
        // Saved whole by setDifficulty().
        m_difficulties = value.toMap();
    } else if (key == QLatin1String("monitors")) {
        // Saved whole by setMonitor().
        m_monitors = value.toMap();
    } else if (key == QLatin1String("engines")) {
        // Saved whole by setEngine(). A game moved to MAME leaves the
        // RetroAchievements filter.
        m_engines = value.toMap();
        emit gamesChanged();
    } else if (key == QLatin1String("recomp_on")) {
        // An engine's own ("recomp_on.neogecomp"), as its row or its page
        // turned it (turnRecomps()); one never turned is on where it is
        // installed (recompWanted()).
        m_recompOn = value.toMap();
    } else if (key == QLatin1String("recomp_menu")) {
        // The engines whose lists have a row on the main menu
        // (get_menu_entries()).
        m_recompMenu = value.toMap();
        emit recompChanged();
    } else if (key == QLatin1String("online_name")) {
        m_onlineName = value.toString().trimmed();
    } else if (key == QLatin1String("relay_server")) {
        // Nothing saved (or a name not among them): the nearest to the
        // system's time zone, as each game is hosted (relay()).
        m_relay = kRelays.value(value.toString());
    } else if (key == QLatin1String("frame_buffers")) {
        m_frameBuffers = value.toString();
    } else if (key == QLatin1String("sound_buffer")) {
        m_soundBuffer = value.toString();
    } else if (key == QLatin1String("show_ping")) {
        m_showPing = isOn(value, false);
    } else if (key == QLatin1String("show_stats")) {
        // From the next game started.
        m_stats = libretro::statsOf(value.toString());
    } else if (key == QLatin1String("mame_vsync")) {
        m_mameVsync = value.toString();
    } else if (key == QLatin1String("own_video_mode")) {
        // Auto unless it says otherwise: unset too, and the Off of the
        // toggle it was before (false), which was its default.
        const QString own = value.toString();
        const OwnModes before = m_ownMode;
        m_ownMode = value.typeId() == QMetaType::Bool ? (value.toBool() ? OwnModes::On : OwnModes::Auto)
                    : own.compare(QLatin1String("On"), Qt::CaseInsensitive) == 0  ? OwnModes::On
                    : own.compare(QLatin1String("Off"), Qt::CaseInsensitive) == 0 ? OwnModes::Off
                                                                                  : OwnModes::Auto;
        // Auto's engine may be another for it (recompDraws()).
        if (m_ownMode != before)
            emit gamesChanged();
    } else if (key == QLatin1String("lan_share")) {
        // On unless it is turned off: unset too.
        m_lanShare = value.toString() != QLatin1String("Off");
        if (!m_lanShare)
            stopLanFiles();
    } else if (key == QLatin1String("lan_sync")) {
        // Smooth unless it says otherwise: unset too.
        m_lanFollow = value.toString() != QLatin1String("Responsive");
    } else if (key == QLatin1String("recomp_input_delay")) {
        // "2 Frames": 2; Auto, unset or anything else: -1.
        bool number = false;
        const int frames = value.toString().section(QLatin1Char(' '), 0, 0).toInt(&number);
        m_recompDelay = number && frames >= 0 && frames <= 8 ? frames : -1;
    } else if (key == QLatin1String("pictures_source")) {
        m_pictures->setSource(value.toString());
    } else if (key == QLatin1String("lan_play")) {
        m_lanPlay = value.toString() == QLatin1String("On");
        if (!m_lanPlay) {
            m_lan->forget();
            m_lanShown.clear();
            m_lanOffers.clear();
            stopLanGame();
        }
        emit gamesChanged();
        emit statusIconsChanged();
    } else if (key == QLatin1String("play_at_startup") && m_appCore) {
        // A favourite's set, or "" for none: the app's startup favourite
        // made it, as a game's options would.
        const QString set = value.toString();
        if (set == startupSet())
            return;
        if (set.isEmpty()) {
            // None: no game of this module's starts with the app. Another
            // module's favourite is left as it is.
            if (!startupSet().isEmpty())
                m_appCore->save_setting(QString(), QStringLiteral("startup_favorite"), QString());
            return;
        }
        // Named as its favourite is.
        QString name = set;
        const QVariantList favorites = m_appCore->get_list(kModuleId, QStringLiteral("favorites"));
        for (const QVariant &v : favorites) {
            const QVariantMap entry = v.toMap();
            if (entry.value(QStringLiteral("path")).toString() == QStringLiteral("game:") + set)
                name = entry.value(QStringLiteral("name"), set).toString();
        }
        m_appCore->save_setting(QString(), QStringLiteral("startup_favorite"),
                                QVariantMap{ { QStringLiteral("module"), kModuleId },
                                             { QStringLiteral("path"), QStringLiteral("game:") + set },
                                             { QStringLiteral("name"), name } });
    }
}

QString ArcadeBackend::startupSet() const {
    if (!m_appCore)
        return QString();
    const QVariantMap startup = m_appCore->get_setting(QString(), QStringLiteral("startup_favorite")).toMap();
    const QString path = startup.value(QStringLiteral("path")).toString();
    if (startup.value(QStringLiteral("module")).toString() != kModuleId || !path.startsWith(QLatin1String("game:")))
        return QString();
    return path.mid(5);
}

void ArcadeBackend::syncStartupGame() {
    // Saving it comes back to applySetting(), which finds them the same.
    const QString set = startupSet();
    if (m_appCore->get_setting(kModuleId, QStringLiteral("play_at_startup")).toString() != set)
        m_appCore->save_setting(kModuleId, QStringLiteral("play_at_startup"), set);
}

void ArcadeBackend::setGamesFolder(const QString &path) {
    QString folder = path;
    if (folder.isEmpty()) {
        const QString media = legacy::env("MEDIA_DIR");
        folder = (media.isEmpty() ? m_dataRoot + QStringLiteral("/media") : media)
                 + QStringLiteral("/Games/Arcade");
    }
    if (folder == m_gamesFolder)
        return;
    m_gamesFolder = folder;
    m_listed = false;
    m_pictures->forgetFolder();
    m_sets.clear();
    m_misnamed.clear();
    m_folders.clear();
    m_otherFolders.clear();
    invalidate();
    qInfo("[Arcade] games folder: %s", qPrintable(m_gamesFolder));
}

void ArcadeBackend::setProblem(const QString &problem) {
    if (problem == m_problem)
        return;
    m_problem = problem;
    emit problemChanged();
}

// Where the emulators are, as last looked for. A step of the cursor on the
// Arcade screen asks several times over (the game's engine, its details, its
// leaderboard, its pictures), and each look walks the PATH and the data
// folder. Kept for a second, and looked for anew when the folder is read, an
// installer ends, a setting changes or a game is about to start
// (forgetPrograms()).
const ArcadeBackend::Programs &ArcadeBackend::programs() const {
    if (!m_programs.looked.isValid() || m_programs.looked.elapsed() > 1000) {
        // One of the user's own first (a MAME built for CRTs, like
        // GroovyMAME), as yt-dlp's is; then the system's.
        m_programs.mame = mame::programPath(m_dataRoot);
        m_programs.retroarch = libretro::programPath(m_dataRoot);
        m_programs.core = libretro::corePath(m_dataRoot);
        m_programs.tadCore = libretro::tadCorePath(m_dataRoot);
        m_programs.recomp.clear();
        m_programs.recompPackaged.clear();
        m_programs.recompVersions.clear();
        m_programs.recompOnlineVersions.clear();
        m_programs.recompHas.clear();
        for (const auto &engine : m_recomps) {
            // The package's own build of its programs where it brings them
            // (FreeBSD's and OpenBSD's, and Linux arm64's of SF3comp), else a
            // download's.
            if (const QString packaged = recompPackagedFolder(*engine); !packaged.isEmpty()) {
                m_programs.recomp.insert(engine->project.id, packaged);
                m_programs.recompPackaged.insert(engine->project.id);
                continue;
            }
            const QString launcher = recomp::launcherPath(engine->project, recompFolder(*engine), recompSystem());
            if (recompDownloadable(*engine) && QFileInfo(launcher).isFile())
                m_programs.recomp.insert(engine->project.id, launcher);
        }
        m_programs.snapFolder.clear();
        m_programs.looked.start();
    }
    return m_programs;
}

void ArcadeBackend::forgetPrograms() {
    m_programs.looked.invalidate();
}

QString ArcadeBackend::mamePath() const {
    return programs().mame;
}

QString ArcadeBackend::retroarchPath() const {
    return programs().retroarch;
}

QString ArcadeBackend::mameIdentity() const {
    const QFileInfo program(mamePath());
    return program.exists() ? fileStamp(program) : QString();
}

// The names in the folders a read goes through, as one digest: the games
// folder's, its bios, snap and titles folders', MAME's own snapshot folders',
// and where catver.ini and FinalBurn Neo's list stand. A look at the folder
// (lookAtNames()) holds it against the last read's to tell whether anything
// was added, taken away or renamed, without asking the card about each file
// as a read does. Names, not a folder's date: a card written in another
// computer keeps its folders' dates as they were.
QByteArray ArcadeBackend::namesOf(const QString &folder, const QString &home, const QString &dat) {
    QCryptographicHash digest(QCryptographicHash::Sha1);
    const auto add = [&digest](const QString &path) {
        QStringList names;
        QDirIterator it(path, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
        while (it.hasNext()) {
            it.next();
            names << it.fileName();
        }
        names.sort();
        digest.addData(path.toUtf8());
        digest.addData("\n");
        for (const QString &name : std::as_const(names)) {
            digest.addData(name.toUtf8());
            digest.addData("\n");
        }
        return names;
    };
    const QStringList top = add(folder);
    for (const QString &name : top) {
        const QString lower = name.toLower();
        if (lower == QLatin1String("bios") || lower == QLatin1String("snap") || lower == QLatin1String("titles"))
            add(folder + QLatin1Char('/') + name);
    }
    add(home + QStringLiteral("/snap"));
    for (const QString &file : { folder + QStringLiteral("/catver.ini"), home + QStringLiteral("/catver.ini"), dat }) {
        const QFileInfo info(file);
        digest.addData(info.exists() ? fileStamp(info).toUtf8() : QByteArray("none"));
        digest.addData("\n");
    }
    return digest.result();
}

ArcadeBackend::Read ArcadeBackend::read(const QString &folder, const QString &home, bool withCache,
                                        const QString &genresFrom, const QString &dat, const QString &datFrom) {
    Read read;
    read.folder = folder;
    // As the folder stands before it is gone through: a file added while
    // the read goes on makes the next look differ, and is read then.
    read.names = namesOf(folder, home, dat);
    // There, so that whoever copies games onto the card sees where they go.
    QDir().mkpath(folder);

    // The sets: unsorted, and no check of each entry's permissions.
    QDirIterator it(folder, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        const bool isFolder = info.isDir();
        QString name;
        QString asMame;   // what MAME opens it as
        if (isFolder) {
            name = info.fileName().toLower();
            if (kNotSets.contains(name)) {
                // As it is named: Samples on a filesystem that tells cases
                // apart isn't samples.
                read.otherFolders.insert(name, info.fileName());
                continue;
            }
            asMame = name;
        } else {
            const QString suffix = info.suffix().toLower();
            if (suffix != QLatin1String("zip") && suffix != QLatin1String("7z"))
                continue;
            name = info.completeBaseName().toLower();
            asMame = name + QLatin1Char('.') + suffix;
        }
        // A zip ahead of a folder of the same name (where a game's CHD is).
        if (read.sets.contains(name) && (isFolder || !read.folders.contains(name)))
            continue;
        read.sets.insert(name, info.fileName());
        read.stamps.insert(name, mame::stampOf(info));
        if (isFolder)
            read.folders.insert(name);
        else
            read.folders.remove(name);
        // MAME opens a set by its name in lower case: where the filesystem
        // tells cases apart (ext4, not the card's exFAT), PACMAN.ZIP isn't
        // the pacman.zip it looks for.
        if (asMame != info.fileName() && mame::isShortName(name)
            && !QFileInfo::exists(folder + QLatin1Char('/') + asMame))
            read.misnamed.insert(name);
        else
            read.misnamed.remove(name);
    }

    // The BIOS sets of a bios folder there, which Check ROMs' results are
    // held against too.
    if (const QString bios = read.otherFolders.value(QStringLiteral("bios")); !bios.isEmpty()) {
        QDirIterator biosSets(folder + QLatin1Char('/') + bios, { QStringLiteral("*.zip"), QStringLiteral("*.7z") },
                              QDir::Files);
        while (biosSets.hasNext()) {
            biosSets.next();
            const QString name = biosSets.fileInfo().completeBaseName().toLower();
            if (!read.stamps.contains(name))
                read.stamps.insert(name, mame::stampOf(biosSets.fileInfo()));
        }
    }

    // What MAME said of the sets, while it hasn't been read: with a full set
    // of MAME's games it is megabytes. What Check ROMs last found, with it.
    read.cacheAsked = withCache;
    if (withCache)
        read.roms = romcheck::load(home + QStringLiteral("/romcheck.json"));
    const QString cachePath = home + QStringLiteral("/games.json");
    if (withCache && QFileInfo::exists(cachePath)) {
        // One that can't be read is as one of another version.
        QJsonObject cache;
        QString why;
        if (!filetext::readJsonObject(cachePath, &cache, &why) && !why.isEmpty())
            qWarning("[Arcade] %s: %s", qPrintable(cachePath), qPrintable(why));
        // The sets MAME had no machine of before it was asked about every set
        // again; in one made by another version, all it had none of.
        const bool older = cache.value(QStringLiteral("version")).toInt() != kCacheVersion;
        for (const QString &key : { QStringLiteral("unknownBefore"), QStringLiteral("unknown") }) {
            if (key == QLatin1String("unknown") && !older)
                continue;
            const QJsonArray before = cache.value(key).toArray();
            for (const QJsonValue &name : before)
                read.unknownBefore.insert(name.toString());
        }
        // Made by an older version, without what this one keeps of each game.
        if (older) {
            qInfo("[Arcade] games.json is from an older version: asking MAME about every game again");
        } else {
            read.identity = cache.value(QStringLiteral("mame")).toString();
            read.build = cache.value(QStringLiteral("build")).toString();
            const QJsonObject machines = cache.value(QStringLiteral("machines")).toObject();
            for (auto m = machines.constBegin(); m != machines.constEnd(); ++m)
                read.machines.insert(m.key(), mame::Machine::fromVariant(m.key(), m.value().toObject().toVariantMap()));
            // Copied here, off the GUI thread (their text is shared).
            read.savedMachines = read.machines;
            read.savedMachines.detach();
            const QJsonArray unknown = cache.value(QStringLiteral("unknown")).toArray();
            for (const QJsonValue &name : unknown)
                read.unknown.insert(name.toString());
        }
    }

    // catver.ini beside the games, else in the module's own folder, read
    // again once it has changed (or another is found).
    QString catver;
    for (const QString &candidate : { folder + QStringLiteral("/catver.ini"), home + QStringLiteral("/catver.ini") }) {
        if (QFileInfo(candidate).isFile()) {
            catver = candidate;
            break;
        }
    }
    const QString from = catver.isEmpty() ? QString() : fileStamp(QFileInfo(catver));
    if (from != genresFrom) {
        read.genresRead = true;
        read.genresFrom = from;
        if (!catver.isEmpty()) {
            read.genres = mame::readGenres(catver);
            qInfo("[Arcade] %lld games' genres from %s", static_cast<long long>(read.genres.size()),
                  qPrintable(catver));
        }
    }

    // FinalBurn Neo's games, read again once its list has changed (an
    // update downloaded, or another found).
    const QString fbneoFrom = dat.isEmpty() ? QString() : fileStamp(QFileInfo(dat));
    if (fbneoFrom != datFrom) {
        read.fbneoRead = true;
        read.fbneoFrom = fbneoFrom;
        if (!dat.isEmpty()) {
            read.fbneoMachines = libretro::readDat(dat, &read.fbneoBios);
            qInfo("[Arcade] %lld of FinalBurn Neo's games from %s", static_cast<long long>(read.fbneoMachines.size()),
                  qPrintable(dat));
        }
    }

    // The pictures: the games folder's snap and titles folders, and MAME's
    // own snapshots.
    read.pictures = ArcadePictures::read(
        folder + QLatin1Char('/') + read.otherFolders.value(QStringLiteral("snap"), QStringLiteral("snap")),
        folder + QLatin1Char('/') + read.otherFolders.value(QStringLiteral("titles"), QStringLiteral("titles")),
        home + QStringLiteral("/snap"), read.sets);
    return read;
}

void ArcadeBackend::startRead() {
    const bool wasScanning = scanning();
    const bool wasReading = std::exchange(m_reading, true);
    m_watcher->setFuture(QtConcurrent::run(&ArcadeBackend::read, m_gamesFolder, m_home, !m_cacheLoaded,
                                           m_genresFrom, libretro::datPath(m_dataRoot), m_fbneoFrom));
    if (!wasReading)
        emit readingChanged();
    if (!wasScanning)
        emit scanningChanged();
}

void ArcadeBackend::onRead() {
    // Taken out of the future rather than copied: a copy would share
    // m_machines with it until the next read, and MAME's first answer would
    // then copy the machines whole on this thread.
    Read read = m_watcher->future().takeResult();
    m_namesRead = read.names;
    m_programsRead = programsStamp();
    m_dirty = false;
    // games.json, whatever folder was read: it is the module's own.
    if (read.cacheAsked && !m_cacheLoaded) {
        m_cacheLoaded = true;
        m_identity = read.identity;
        m_build = read.build;
        // MAME's version known from the cache, as from its first answer:
        // a download of it older than this OSD/OS's rises (after this read
        // is done with, as a download stops the asking).
        if (!m_build.isEmpty())
            QTimer::singleShot(0, this, &ArcadeBackend::raiseOwnDownloads);
        m_machines = std::move(read.machines);
        // The saves' copy of them, before any save.
        m_unsaved.clear();
        m_unsavedAfresh = false;
        m_pictureSaves.start([saved = m_savedMachines, machines = std::move(read.savedMachines)]() mutable {
            *saved = std::move(machines);
        });
        m_unknown = std::move(read.unknown);
        m_unknownBefore = std::move(read.unknownBefore);
        // Unless a check has ended meanwhile.
        if (!m_roms.checked.isValid())
            m_roms = std::move(read.roms);
        invalidate();
    }
    // Another folder chosen meanwhile, or the list opened again since this
    // began: read again.
    const bool again = std::exchange(m_readAgain, false);
    if (again || read.folder != m_gamesFolder) {
        startRead();
        return;
    }
    m_listed = true;
    m_otherFolders = std::move(read.otherFolders);
    // What Check ROMs found holds while the archives are as they were.
    if (read.stamps != m_stamps) {
        m_stamps = std::move(read.stamps);
        invalidate();
    }
    // The list stays as it was made while the folder is as it was.
    if (read.sets != m_sets || read.misnamed != m_misnamed) {
        m_sets = std::move(read.sets);
        m_misnamed = std::move(read.misnamed);
        m_folders = std::move(read.folders);
        invalidate();
    }
    if (read.genresRead) {
        m_genresFrom = read.genresFrom;
        m_genres = std::move(read.genres);
        invalidate();
    }
    if (read.fbneoRead) {
        m_fbneoFrom = read.fbneoFrom;
        m_fbneoMachines = std::move(read.fbneoMachines);
        m_fbneoBios = std::move(read.fbneoBios);
        // The games MAME doesn't know that it has, and the filters made of
        // the games it plays, made again.
        invalidate();
    }
    m_pictures->takeRead(std::move(read.pictures));
    m_reading = false;
    // The recomp engines' sets checked as they are now.
    startRecompChecks();
    // Games and no catver.ini for their genres: one downloaded.
    if (m_genresFrom.isEmpty() && !m_sets.isEmpty())
        downloadGenres();
    // Read the Games Again, asked while this read went on, as rescan() does
    // it: unless MAME is being asked already (a game paused it), what it said
    // of every set is forgotten, and it is asked about them all.
    if (std::exchange(m_rescanAfterRead, false) && !scanning()) {
        // games.json stays as it was until MAME has answered again (rescan()).
        forget();
        m_scanAfterRead = true;
    }
    if (std::exchange(m_scanAfterRead, false)) {
        // A MAME changed (an update, a drop-in) may know the sets
        // differently: all of them are asked about again. With none there
        // is nothing to ask, and what the last one said is kept.
        const QString identity = mameIdentity();
        if (!identity.isEmpty() && identity != m_identity) {
            if (!m_identity.isEmpty())
                qInfo("[Arcade] MAME has changed: asking it about every game again");
            forget();
            m_identity = identity;
        }
        m_scanFailed = false;
        checkProblem();
        startScan();
    }
    emit readingChanged();
    // Unless MAME is asked about the sets now (startScan() says so).
    if (!scanning())
        emit scanningChanged();
    // The folders shown list the folder as it is now.
    emitShown();
    const QList<std::function<void()>> waiting = std::exchange(m_afterRead, {});
    for (const std::function<void()> &fn : waiting)
        fn();
    // Check ROMs, asked for before the folder had been read.
    startRomCheck();
}

void ArcadeBackend::afterRead(std::function<void()> fn) {
    if (m_listed && m_cacheLoaded && !m_reading) {
        fn();
        return;
    }
    m_afterRead << std::move(fn);
    if (!m_reading)
        startRead();
}

void ArcadeBackend::checkProblem() {
    forgetPrograms();
    // The folder first: without it there is no list for anything else to
    // stand in the way of.
    const QFileInfo folder(m_gamesFolder);
    m_folderReadable = folder.isDir() && folder.isReadable() && folder.isExecutable();
    tellProblem();
}

void ArcadeBackend::tellProblem() {
    if (!m_folderReadable)
        setProblem(QStringLiteral("The games folder can't be read: ") + m_gamesFolder);
    else if (mameMissed())
        setProblem(QStringLiteral("MAME is not installed"));
    else if (m_scanFailed)
        setProblem(QStringLiteral("MAME could not list the games"));
    else
        setProblem(QString());
}

bool ArcadeBackend::mameMissed() const {
    if (!mamePath().isEmpty())
        return false;
    const QStringList &games = index().games;
    if (games.isEmpty())
        return true;
    QSet<QString> parents;
    for (const auto &engine : m_recomps) {
        const QString &id = engine->project.id;
        if (!recompOn(id))
            continue;
        for (const QString &set : games) {
            const recomp::Game *game = recompCatalog(id).gameOf(set);
            if (game && (recompPlays(id, set) || recompAwaited(set)))
                parents.unite(QSet<QString>(game->parents.cbegin(), game->parents.cend()));
        }
    }
    return std::any_of(games.cbegin(), games.cend(), [this, &parents](const QString &set) {
        return engineFor(set, fbneoReady(), false) == QLatin1String("mame") && !recompAwaited(set)
               && (!parents.contains(set) || m_engines.contains(set));
    });
}

void ArcadeBackend::refresh() {
    forgetPrograms();
    // The folder, games.json until it has been read, catver.ini and the
    // pictures put there since, or taken in a game; then MAME is asked about
    // what it hasn't been (onRead()). A read under way is followed by
    // another, the folder having perhaps changed since it began.
    m_scanAfterRead = true;
    // The lobby's rooms with the list, for Online Games, and the local
    // network's, for LAN Games.
    refreshRooms();
    refreshLanRooms();
    // An engine whose raise failed (no network yet), tried again.
    raiseRecomps();
    // Read before, and nothing known to have changed since: the list stays
    // as it is, on the screen at once, while a look at the folders' names
    // says whether it has to be read again (lookAtNames()). With a full set
    // a read asks the card about tens of thousands of files, at every
    // opening of the module.
    if (m_listed && m_cacheLoaded && !m_reading && !m_dirty && !m_namesRead.isEmpty()) {
        lookAtNames();
        return;
    }
    readAgain();
}

// The emulators as they stand, looked for anew: which programs and core,
// and of what date and size.
QString ArcadeBackend::programsStamp() const {
    m_programs.looked.invalidate();
    QString stamp;
    QStringList paths{ programs().mame, programs().retroarch, programs().core };
    // The recomp engines installed, after them.
    for (const auto &engine : m_recomps) {
        if (const QString launcher = programs().recomp.value(engine->project.id); !launcher.isEmpty())
            paths << launcher;
    }
    for (const QString &path : std::as_const(paths)) {
        const QFileInfo info(path);
        stamp += (path.isEmpty() || !info.exists() ? QStringLiteral("none") : path + QLatin1Char(' ') + fileStamp(info))
                 + QLatin1Char('\n');
    }
    return stamp;
}

void ArcadeBackend::markChanged() {
    m_dirty = true;
}

void ArcadeBackend::lookAtNames() {
    if (m_looking)
        return;
    m_looking = true;
    const QString folder = m_gamesFolder;
    whenDone(QtConcurrent::run(&ArcadeBackend::namesOf, folder, m_home, libretro::datPath(m_dataRoot)),
             [this, folder](const QByteArray &names) {
        m_looking = false;
        // Another MAME, RetroArch or core (an update, a drop-in), or one
        // gone, knows or plays the sets differently.
        if (folder != m_gamesFolder || m_dirty || names != m_namesRead || programsStamp() != m_programsRead) {
            qInfo("[Arcade] The games folder or an emulator has changed: reading the games again");
            readAgain();
            return;
        }
        // As it was: what a read ends with, the problem looked for and MAME
        // asked about any game it hasn't been.
        m_scanAfterRead = false;
        m_scanFailed = false;
        checkProblem();
        startScan();
        emit lookedAtNames();
        // Check ROMs, asked for while the folder was looked at.
        startRomCheck();
    });
}

void ArcadeBackend::readAgain() {
    if (m_reading)
        m_readAgain = true;
    else
        startRead();
}

void ArcadeBackend::rescan() {
    // Read in full, whatever a look at the folder's names would say.
    markChanged();
    // The list of genres too, at once.
    m_genresAgain->stop();
    // Every game's pictures too, once the games have been read again
    // (emitShown()): a look under way starts anew then.
    m_pictures->lookAgain();
    // Asked while the folder is read, or before games.json has been, whose
    // sets MAME has no machine of are to be kept apart as it is asked
    // again: once it has been (onRead()).
    if (m_reading || !m_cacheLoaded) {
        m_rescanAfterRead = true;
        if (!m_reading)
            refresh();
        return;
    }
    if (scanning())
        return;
    // games.json stays as it was until MAME has answered again (the scan
    // saves as it goes): stopped before then, the next start has what it
    // said before rather than no games at all.
    forget();
    refresh();
}

void ArcadeBackend::forget() {
    // Until it has answered again: the games only FinalBurn Neo has still
    // play in it. Not those it has answered for since it last had none.
    for (auto it = m_machines.cbegin(); it != m_machines.cend(); ++it)
        m_unknownBefore.remove(it.key());
    m_unknownBefore.unite(m_unknown);
    m_machines.clear();
    m_unsaved.clear();
    m_unsavedAfresh = true;
    m_unknown.clear();
    m_build.clear();
    m_held = true;
    invalidate();
}

// ---------------------------------------------------------------------------
// What MAME says of the sets (-listxml), kept in games.json (read with the
// folder, read()).

void ArcadeBackend::saveCache() {
    // Off the app's thread: tens of thousands of machines made into JSON and
    // flushed to the card take seconds on a Pi. Not from a snapshot of
    // m_machines (the containers are implicitly shared): MAME answers on
    // while a save made during the scan runs, and its first answer then
    // copied all the machines on this thread, at every save. The saves keep
    // a copy of their own (m_savedMachines), sent what MAME has answered
    // since the last; the sets' names, few, go as a snapshot. The machines
    // go in by name in order, so that each insert into the JSON object
    // appends: in hash order each one moved every key after it, which was
    // quadratic. One save at a time, in order (m_pictureSaves is one
    // thread), so the last written is the newest; the pool waits for the
    // last as the backend goes.
    m_cacheSaved.start();
    QList<mame::Machine> answered = std::exchange(m_unsaved, {});
    const bool afresh = std::exchange(m_unsavedAfresh, false);
    const QSet<QString> unknown = m_unknown;
    const QSet<QString> unknownBefore = m_unknownBefore;
    const QString identity = m_identity;
    const QString build = m_build;
    const QString home = m_home;
    m_pictureSaves.start([saved = m_savedMachines, added = std::move(answered), afresh, unknown, unknownBefore,
                          identity, build, home] {
        if (afresh)
            saved->clear();
        for (const mame::Machine &machine : added)
            saved->insert(machine.name, machine);
        const QHash<QString, mame::Machine> &machines = *saved;
        QStringList names = machines.keys();
        names.sort();
        QJsonObject object;
        for (const QString &name : std::as_const(names))
            object.insert(name, QJsonObject::fromVariantMap(machines.value(name).toVariant()));
        const auto sorted = [](const QSet<QString> &sets) {
            QStringList list(sets.cbegin(), sets.cend());
            list.sort();
            return QJsonArray::fromStringList(list);
        };
        const QJsonObject cache{ { QStringLiteral("version"), kCacheVersion },
                                 { QStringLiteral("mame"), identity },
                                 { QStringLiteral("build"), build },
                                 { QStringLiteral("machines"), object },
                                 { QStringLiteral("unknown"), sorted(unknown) },
                                 { QStringLiteral("unknownBefore"), sorted(unknownBefore) } };
        QDir().mkpath(home);
        writeFileAtomically(home + QStringLiteral("/games.json"), QJsonDocument(cache).toJson(QJsonDocument::Compact));
    });
}

void ArcadeBackend::startScan() {
    if (scanning() || mamePath().isEmpty())
        return;
    QStringList ask;
    for (auto it = m_sets.cbegin(); it != m_sets.cend(); ++it) {
        if (unanswered(it.key()))
            ask << it.key();
    }
    if (ask.isEmpty())
        return;
    ask.sort();
    qInfo("[Arcade] Asking MAME about %lld games", static_cast<long long>(ask.size()));
    m_toAsk = ask;
    // The games it has answered for before stay listed, those asked about
    // coming in as it answers (index()); with none there is no list yet.
    invalidate();
    const QStringList &games = index().games;
    m_held = std::none_of(games.cbegin(), games.cend(),
                          [this](const QString &set) { return m_machines.contains(set) || m_unknown.contains(set); });
    // Not beside a game started while the folder was read, nor MAME's
    // download: once it has ended (scanNext()).
    scanNext();
    emit scanningChanged();
}

bool ArcadeBackend::mameMayRun() const {
    return !running() && !m_mameInstaller->running();
}

void ArcadeBackend::scanNext() {
    // Not beside what mameMayRun() names, which would share the machine
    // with it or replace its MAME: resumeMame() asks again as that ends.
    if (!mameMayRun())
        return;
    // Not two of MAME's at once: a check's part waits for the asking.
    m_romCheck->pause();
    m_asked = m_toAsk.mid(0, kBatch);
    m_toAsk = m_toAsk.mid(kBatch);
    m_reader.reset();
    QDir().mkpath(m_home);
    m_scan = new QProcess(this);
    m_scan->setWorkingDirectory(m_home);
    // What it says on stderr is only which sets it has no machine of, which
    // the XML says too.
    m_scan->setStandardErrorFile(QProcess::nullDevice());
    connect(m_scan, &QProcess::readyReadStandardOutput, this, [this] {
        m_reader.addData(m_scan->readAllStandardOutput());
        takeMachines();
    });
    whenOver(m_scan, this, [this](const ProcessEnd &end) { onScanFinished(end); });
    const QString mame = mamePath();
    m_scan->setProcessEnvironment(childenv::forProgram(mame));
    m_scan->start(mame, QStringList{ QStringLiteral("-listxml"), QStringLiteral("-nodtd") } + m_asked);
    m_scanTimer->start();
}

void ArcadeBackend::pauseScan() {
    // The engines' programs being packed too (makeRecompRoom()): what isn't
    // yet, once the game has ended.
    if (m_packing)
        m_packing->end();
    if (!m_scan)
        return;
    // Not a failure: what it listed in full is kept, nothing is taken for a
    // set it has no machine of, and the asking goes on after the game.
    m_scanTimer->stop();
    m_scan->disconnect(this);
    m_scan->kill();
    m_scan->waitForFinished(1000);
    m_scan->deleteLater();
    m_scan = nullptr;
    QStringList again;
    for (const QString &name : std::as_const(m_asked)) {
        if (!m_machines.contains(name))
            again << name;
    }
    m_asked.clear();
    m_toAsk = again + m_toAsk;
    invalidate();
    // It had listed every set it was asked about, and only had to exit.
    // A check's part stays held: what stopped the asking (a game, MAME's
    // download) is about to start, and goes on with it should it not.
    if (m_toAsk.isEmpty())
        finishScan();
}

void ArcadeBackend::takeMachines() {
    const QList<mame::Machine> machines = m_reader.take();
    for (const mame::Machine &machine : machines) {
        // Only what was asked: the devices the games are made of come too.
        // They are listed once their batch is done with (index()).
        if (m_asked.contains(machine.name)) {
            m_machines.insert(machine.name, machine);
            m_unsaved.append(machine);   // for the next save (saveCache())
        }
    }
}

void ArcadeBackend::onScanFinished(const ProcessEnd &end) {
    if (!m_scan)
        return;
    m_scanTimer->stop();
    m_reader.addData(m_scan->readAllStandardOutput());
    takeMachines();
    // An answer whole: the sets it has no machine of it says it hasn't
    // (exit code 5), and those it lists it lists in full.
    const bool answered = end.how == ProcessEnd::Exited
                          && (end.code == 0 || end.code == kNoSuchSystem) && !m_reader.failed();
    if (answered) {
        for (const QString &name : std::as_const(m_asked)) {
            if (!m_machines.contains(name))
                m_unknown.insert(name);
        }
        invalidate();
        if (!m_reader.build().isEmpty()) {
            m_build = m_reader.build();
            // Once this batch is done with: a download it starts stops the
            // asking (pauseScan()), which deletes the process this is about.
            QTimer::singleShot(0, this, &ArcadeBackend::raiseOwnDownloads);
        }
        // Kept as it comes, every so often: a session shorter than the whole
        // scan of a full set (a Pi powered off before the end) keeps what was
        // answered, instead of asking about every set again next time.
        if (!m_toAsk.isEmpty() && (!m_cacheSaved.isValid() || m_cacheSaved.elapsed() >= kCacheSaveMs))
            saveCache();
    } else {
        qWarning("[Arcade] MAME could not list the games (exit %d): %s", end.code,
                 qPrintable(m_scan->errorString()));
        m_scanFailed = true;
        // The rest are asked about the next time the list opens.
        m_toAsk.clear();
    }
    QProcess *scan = std::exchange(m_scan, nullptr);
    scan->disconnect(this);
    scan->deleteLater();
    m_asked.clear();
    if (!m_toAsk.isEmpty()) {
        // The games answered for come into the list shown.
        if (!m_held)
            emitShown();
        // Not beside a game, which would share the machine with it: the rest
        // once it has ended (scanNext()).
        scanNext();
        return;
    }
    finishScan();
    // The sets that came into the folder meanwhile: a read that listed them
    // while this went on left them for its end (startScan()). Not after an
    // asking that failed, which would fail again: the next time the list
    // opens.
    if (!m_scanFailed)
        startScan();
    resumeRomCheck();
}

void ArcadeBackend::finishScan() {
    // Every set answered for: what MAME said before is said again or no
    // longer so.
    if (!m_scanFailed) {
        m_unknownBefore.clear();
        m_held = false;
    }
    // Those it never answered for are listed by their names.
    invalidate();
    saveCache();
    checkProblem();
    emit scanningChanged();
    emitShown();
}

void ArcadeBackend::emitShown() {
    // Taken first: the folders shown ask again as these come in.
    const QSet<QString> shown = std::exchange(m_shown, {});
    for (const QString &path : shown)
        emit entriesReady(path);
    emit gamesChanged();
    m_pictures->gamesRead();
}

// ---------------------------------------------------------------------------
// The filters.

bool ArcadeBackend::isUnrecognized(const QString &set) const {
    // A mod of a set TAD reComp plays: a game of its own, which no other
    // engine knows.
    if (isTadMod(set))
        return false;
    // A set only a recomp engine knows is a game too, once its check found
    // it whole.
    return !mame::isShortName(set) || m_misnamed.contains(set)
           || (mameLacks(set) && !fbneoHas(set) && !tadHas(set) && recompFor(set).isEmpty());
}

bool ArcadeBackend::unanswered(const QString &set) const {
    // Not one MAME couldn't open by its name: it is under Not Recognized
    // whatever MAME says.
    return mame::isShortName(set) && !m_misnamed.contains(set) && !m_machines.contains(set) && !m_unknown.contains(set);
}

bool ArcadeBackend::mameLacks(const QString &set) const {
    return m_unknown.contains(set) || (m_unknownBefore.contains(set) && !m_machines.contains(set));
}

bool ArcadeBackend::fbneoOnly(const QString &set) const {
    return mameLacks(set) && fbneoHas(set);
}

bool ArcadeBackend::isGame(const QString &set) const {
    if (!m_sets.contains(set) || isUnrecognized(set))
        return false;
    // One MAME wasn't asked about (there is none) and FinalBurn Neo hasn't is
    // listed by its name, but a BIOS set by FinalBurn Neo's list.
    const mame::Machine *machine = machineOf(set);
    if (!machine)
        return !m_fbneoBios.contains(set);
    // Hide Bootlegs: the makers' own releases alone, whichever of
    // MAME and FinalBurn Neo's list describes the set.
    if (!machine->isGame() || (m_hideBootlegs && mame::isBootlegOrHack(*machine)))
        return false;
    // Hide Incomplete Games: those Check ROMs found files missing of for
    // every engine that knows them, but a recomp engine that plays them
    // (its own check passed).
    if (m_hideIncomplete && romsIncomplete(set) && recompFor(set).isEmpty())
        return false;
    // Regions: a set of several ("(Japan / World)") goes once they all are
    // off, one whose name gives none never.
    if (m_hiddenRegions.isEmpty())
        return true;
    const QStringList regions = mame::regionsOf(machine->description);
    return regions.isEmpty() || !std::all_of(regions.cbegin(), regions.cend(), [this](const QString &region) {
        return m_hiddenRegions.contains(region);
    });
}

const mame::Machine *ArcadeBackend::machineOf(const QString &set) const {
    if (const auto machine = m_machines.constFind(set); machine != m_machines.constEnd())
        return &machine.value();
    if (const auto machine = m_fbneoMachines.constFind(set); machine != m_fbneoMachines.constEnd() && fbneoHas(set))
        return &machine.value();
    if (isTadMod(set)) {
        // Made as it is asked for, the set's own as it is now: the node
        // stays, its value made anew.
        mame::Machine &mod = m_modMachines[set];
        mod = tadModMachine(set);
        return &mod;
    }
    return nullptr;
}

bool ArcadeBackend::isTadMod(const QString &set) const {
    return !libretro::tadModOf(set).isEmpty() && m_sets.contains(set) && !m_folders.contains(set)
           && m_sets.value(set).endsWith(QLatin1String(".zip"), Qt::CaseInsensitive);
}

bool ArcadeBackend::tadHas(const QString &set) const {
    // TAD reComp opens a zip (or a mod's .tadpatch), never a 7z or a folder.
    return (libretro::tadPlays(set) || isTadMod(set)) && m_sets.contains(set) && !m_folders.contains(set)
           && !m_misnamed.contains(set) && m_sets.value(set).endsWith(QLatin1String(".zip"), Qt::CaseInsensitive);
}

mame::Machine ArcadeBackend::tadModMachine(const QString &set) const {
    const QString of = libretro::tadModOf(set);
    mame::Machine machine;
    if (const auto known = m_machines.constFind(of); known != m_machines.constEnd())
        machine = *known;
    else if (const auto listed = m_fbneoMachines.constFind(of); listed != m_fbneoMachines.constEnd())
        machine = *listed;
    else {
        machine.description = libretro::tadTitle(of);
        machine.manufacturer = QStringLiteral("TAD Corporation");
    }
    machine.name = set;
    machine.cloneOf = of;
    // Its name after the game's, as the file names it ("bloodbroja-dB_Multi6-
    // v0.1.zip": "Blood Bros. [dB_Multi6-v0.1] (Japan, rev A)"), so that the
    // title the lists show (mame::titleOf()) tells it from its set.
    const QString file = m_sets.value(set);
    const QString mod = QFileInfo(file).completeBaseName().mid(of.size() + 1);
    QString description = machine.description.isEmpty() ? of : machine.description;
    const qsizetype paren = description.indexOf(QLatin1String(" ("));
    description.insert(paren > 0 ? paren : description.size(), QStringLiteral(" [%1]").arg(mod));
    machine.description = description;
    // TAD reComp's native program in it: its six players' inputs, read once
    // for each version of the zip.
    const QString stamp = m_stamps.value(set);
    auto native = m_tadNative.constFind(set);
    if (native == m_tadNative.constEnd() || native->first != stamp) {
        bool has = false;
        for (const QString &name : zipfiles::list(m_gamesFolder + QLatin1Char('/') + file)) {
            if (name == QLatin1String(libretro::kTadNativeProgram)
                || name.endsWith(QLatin1Char('/') + QLatin1String(libretro::kTadNativeProgram))) {
                has = true;
                break;
            }
        }
        native = m_tadNative.insert(set, { stamp, has });
    }
    if (native->second)
        machine.players = libretro::kMostPorts;
    else if (machine.players <= 0)
        machine.players = 2;
    return machine;
}

QString ArcadeBackend::descriptionOf(const QString &set) const {
    const mame::Machine *machine = machineOf(set);
    if (machine && !machine->description.isEmpty())
        return machine->description;
    // One neither MAME nor FinalBurn Neo knows, as its recomp engine names it.
    const QString engine = mameLacks(set) ? recompFor(set) : QString();
    const recomp::Game *game = engine.isEmpty() ? nullptr : recompCatalog(engine).gameOf(set);
    return game && !game->name.isEmpty() ? game->name : set;
}

QString ArcadeBackend::sortKey(const QString &set) const {
    return descriptionOf(set).toCaseFolded();
}

QString ArcadeBackend::titleOf(const QString &set) const {
    return mame::titleOf(descriptionOf(set));
}

const ArcadeBackend::Index &ArcadeBackend::index() const {
    if (m_indexed)
        return m_index;
    Index index;
    QList<std::pair<QString, QString>> byName;   // the name sorted by, the set
    byName.reserve(m_sets.size());
    const bool asking = m_scan || !m_toAsk.isEmpty();
    const QSet<QString> batch(m_asked.cbegin(), m_asked.cend());
    for (auto it = m_sets.cbegin(); it != m_sets.cend(); ++it) {
        const QString &set = it.key();
        // Neither a game nor one not recognized until MAME has said, and
        // told the views so (emitShown()): the list doesn't move under the
        // cursor as the answer comes in.
        if (asking && (batch.contains(set) || unanswered(set)))
            continue;
        if (isUnrecognized(set))
            index.unknown << set;
        else if (isGame(set))
            byName.append({ sortKey(set), set });
    }
    std::sort(byName.begin(), byName.end());
    index.games.reserve(byName.size());
    QList<const mame::Machine *> machines;
    machines.reserve(byName.size());
    for (const auto &[name, set] : std::as_const(byName)) {
        index.games << set;
        machines << machineOf(set);
    }
    // A kind at a time: with a full set's tens of thousands of games, each
    // kind's folders looked up again for every one of them took longer than
    // the rest of this together.
    for (const auto &kind : kKinds) {
        const QString k = QLatin1String(kind.first);
        QMap<QString, QStringList> &places = index.places[k];
        for (qsizetype i = 0; i < index.games.size(); ++i) {
            const QString place = placeOf(k, index.games.at(i), machines.at(i));
            if (!place.isEmpty())
                places[place] << index.games.at(i);
        }
    }
    index.unknown.sort();
    for (const auto &kind : kKinds) {
        const QString k = QLatin1String(kind.first);
        index.sorted.insert(k, sortPlaces(k, index.places.value(k).keys()));
    }
    m_index = std::move(index);
    m_indexed = true;
    m_searchTexts.clear();
    m_searchFound = false;
    return m_index;
}

const QStringList &ArcadeBackend::searchTexts() const {
    const Index &games = index();
    if (m_searchTexts.isEmpty() && !games.games.isEmpty()) {
        m_searchTexts.reserve(games.games.size());
        for (const QString &set : games.games)
            m_searchTexts << searchable(descriptionOf(set)) + QLatin1Char(' ') + searchable(set);
    }
    return m_searchTexts;
}

QStringList ArcadeBackend::searchSets(const QString &words) const {
    const Index &games = index();
    const QStringList wanted = searchable(words).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (wanted.isEmpty())
        return games.games;
    const QStringList &texts = searchTexts();
    const QString whole = wanted.join(QLatin1Char(' '));
    // The words run together, as a name's signs go: "pac man" is Pac-Man's
    // "pacman".
    const QString joined = wanted.join(QString());
    const QString wordStart = QLatin1Char(' ') + wanted.first();
    QStringList best, next, rest;
    for (qsizetype i = 0; i < games.games.size(); ++i) {
        const QString &text = texts.at(i);
        if (!std::all_of(wanted.cbegin(), wanted.cend(), [&text](const QString &word) { return text.contains(word); }))
            continue;
        const QString &set = games.games.at(i);
        // Its name, or its set, what was typed; a word of either starting
        // with its first word; or the words anywhere in them.
        if (text.startsWith(whole) || text.startsWith(joined) || text.endsWith(QLatin1Char(' ') + whole))
            best << set;
        else if (text.startsWith(wanted.first()) || text.contains(wordStart))
            next << set;
        else
            rest << set;
    }
    return best + next + rest;
}

const QStringList &ArcadeBackend::searchRows() const {
    // The index first: a new one drops what was found in the last.
    index();
    if (!m_searchFound) {
        m_searchRows = QStringList{ QString() } + searchSets(m_search);
        m_searchFound = true;
    }
    return m_searchRows;
}

int ArcadeBackend::setSearch(const QString &words) {
    if (words != m_search) {
        m_search = words;
        m_searchFound = false;
    }
    return static_cast<int>(filterSets(QStringLiteral("search")).size());
}

QString ArcadeBackend::placeOf(const QString &kind, const QString &set, const mame::Machine *machine) const {
    if (kind == QLatin1String("genres")) {
        // A clone's own, else its parent's.
        const QString genre = m_genres.value(set);
        return genre.isEmpty() && machine && !machine->cloneOf.isEmpty() ? m_genres.value(machine->cloneOf) : genre;
    }
    if (!machine)
        return QString();
    if (kind == QLatin1String("players"))
        return machine->players > 0 ? QString::number(machine->players) : QString();
    if (kind == QLatin1String("years")) {
        const QString decade = mame::decadeOf(machine->year);
        return decade.isEmpty() ? QStringLiteral("unknown") : decade;
    }
    return mame::makerOf(machine->manufacturer);
}

QVariantList ArcadeBackend::placeFilters() const {
    QVariantList list;
    for (const auto &kind : kKinds) {
        const QString k = QLatin1String(kind.first);
        const QMap<QString, QStringList> places = index().places.value(k);
        const QList<std::pair<QString, QString>> sorted = index().sorted.value(k);
        for (const auto &[place, name] : sorted) {
            const QString id = k + QLatin1Char('/') + place;
            if (menuShows(id))
                list << filter(id, name, places.value(place).size());
        }
    }
    return list;
}

bool ArcadeBackend::menuShows(const QString &filter) const {
    return (!m_menuList.isEmpty() && filter == m_menuList) || m_menuFilters.value(filter, shownByDefault(filter)).toBool();
}

QStringList ArcadeBackend::filterSets(const QString &filter) const {
    // The lists as they are kept, but for what is no game in the folder now:
    // Favorites by name, Recently Played latest first.
    if (filter == QLatin1String("favorites") || filter == QLatin1String("recent")) {
        QStringList sets;
        const QStringList listed = listedSets(filter);
        for (const QString &set : listed) {
            if (isGame(set) && !sets.contains(set))
                sets << set;
        }
        if (filter == QLatin1String("favorites")) {
            std::sort(sets.begin(), sets.end(),
                      [this](const QString &a, const QString &b) { return sortKey(a) < sortKey(b); });
        }
        return sets;
    }
    // The rooms of the lobby, or of the local network, a game's as often as
    // it is hosted; the whole lobby's, "" for a game not in the folder.
    if (isRoomFilter(filter))
        return roomSets(filterRooms(filter));
    // The rest once MAME has said what the sets are.
    if (listHeld())
        return QStringList();
    // Search's own row, then the games found.
    if (filter == QLatin1String("search"))
        return searchRows();
    if (filter == QLatin1String("achievements") || filter == QLatin1String("netplay")
        || filter == QLatin1String("vertical") || isEngineList(filter) || recompOf(filter))
        return madeSets(filter);
    const Index &games = index();
    if (filter == QLatin1String("all"))
        return games.games;
    if (filter == QLatin1String("unknown"))
        return games.unknown;
    const int slash = filter.indexOf(QLatin1Char('/'));
    return slash < 0 ? QStringList() : games.places.value(filter.left(slash)).value(filter.mid(slash + 1));
}

QVariantList ArcadeBackend::filterRooms(const QString &filter) const {
    if (filter == QLatin1String("lobby"))
        return m_onlinePlay ? lobby().value(QStringLiteral("rooms")).toList() : QVariantList();
    if (filter == QLatin1String("online")) {
        // Join by Code last, after every room.
        QVariantList list = rooms();
        if (const std::optional<QVariantMap> code = codeRow())
            list << *code;
        return list;
    }
    return filter == QLatin1String("lan") ? lanRooms() : QVariantList();
}

QVariantList ArcadeBackend::filters() {
    QVariantList list;
    // The games read, and some among the sets: All Games first. While MAME
    // is asked about them all, or with none, only what has a game on it
    // already, and with nothing the screen says why there are no games.
    const bool haveGames = !listHeld() && !index().games.isEmpty();
    if (haveGames)
        list << filter(QStringLiteral("all"), QStringLiteral("All Games"), index().games.size());
    // Favorites and Recently Played, while Menu Filters shows them, with or
    // without a game on them: the screen says so (filterStatus()).
    for (const auto &[id, name] : kLists) {
        if (!ownList(QLatin1String(id)) || !menuShows(QLatin1String(id)))
            continue;
        const qsizetype count = filterSets(QLatin1String(id)).size();
        if (count > 0 || haveGames)
            list << filter(QLatin1String(id), QLatin1String(name), count);
    }
    // LAN Games with LAN Play on, Online Games and the whole lobby with
    // Online Play on, whether or not anyone hosts a game: the screen says why
    // there is none (lanStatus(), filterStatus(), the lobby's state). A game
    // hosted on the network or in the lobby, which is read with the list,
    // is there while MAME is still asked too.
    if (const qsizetype lan = lanRooms().size(); lan > 0 || (m_lanPlay && haveGames))
        list << filter(QStringLiteral("lan"), QStringLiteral("LAN Games"), lan);
    // Online Games' count has its Join by Code row in it, which the screen
    // reads apart (codeRow) for what it says of the rooms.
    if (const qsizetype online = rooms().size(); online > 0 || (m_onlinePlay && haveGames)) {
        const bool code = codeRow().has_value();
        QVariantMap made = filter(QStringLiteral("online"), QStringLiteral("Online Games"), online + (code ? 1 : 0));
        made.insert(QStringLiteral("codeRow"), code);
        list << made;
    }
    if (m_onlinePlay && haveGames)
        list << filter(QStringLiteral("lobby"), QStringLiteral("RetroArch Lobby"), m_lobby.size());
    // RetroAchievements, Playable Online and Vertical Games, made of what
    // each game is (madeSets()): with a game on them.
    for (const auto &[id, name] : kLists) {
        if (ownList(QLatin1String(id)) || !menuShows(QLatin1String(id)))
            continue;
        if (const qsizetype count = filterSets(QLatin1String(id)).size(); count > 0)
            list << filter(QLatin1String(id), QLatin1String(name), count);
    }
    // TAD reComp's games and each recomp engine's, with a game on them.
    for (const auto &[id, name] : engineLists()) {
        if (!menuShows(id))
            continue;
        if (const qsizetype count = filterSets(id).size(); count > 0)
            list << filter(id, name, count);
    }
    if (listHeld())
        return list;
    list << placeFilters();
    // Not Recognized while Menu Filters shows it, and in All Games' place
    // when none of the sets is a game: the screen says why.
    const Index &games = index();
    if (!games.unknown.isEmpty() && (menuShows(QLatin1String(kUnknown.first)) || games.games.isEmpty()))
        list << filter(QLatin1String(kUnknown.first), QLatin1String(kUnknown.second), games.unknown.size());
    // Search last: on the Arcade screen its keys lie past it, and ► from
    // their right end goes on round to the first filter.
    if (!games.games.isEmpty())
        list << filter(QStringLiteral("search"), QStringLiteral("Search"), filterSets(QStringLiteral("search")).size());
    return list;
}

QVariantList ArcadeBackend::filterGames(const QString &filter, int first, int count) {
    QVariantList games;
    // A filter of rooms read once, its sets from them.
    const QVariantList rooms = isRoomFilter(filter) ? filterRooms(filter) : QVariantList();
    const QStringList sets = isRoomFilter(filter) ? roomSets(rooms) : filterSets(filter);
    if (first < 0 || count <= 0 || first >= sets.size())
        return games;
    const bool unknown = filter == QLatin1String("unknown");
    const QStringList favorites = unknown ? QStringList()
                                  : filter == QLatin1String("favorites") ? sets
                                  : listedSets(QStringLiteral("favorites"));
    const int last = static_cast<int>(std::min<qsizetype>(sets.size(), qsizetype(first) + count));
    // A room: the game, who hosts it, and the room joined, with what is said
    // of it for the box (info); of the whole lobby, the room too, which may
    // be another core's game, by the name its host gave it.
    const bool lan = filter == QLatin1String("lan");
    const bool lobby = filter == QLatin1String("lobby");
    for (int i = first; i < last; ++i) {
        const QString &set = sets.at(i);
        if (!rooms.isEmpty() && rooms.value(i).toMap().value(QStringLiteral("joinCode")).toBool()) {
            // Online Games' Join by Code, which opens the code's keys.
            const QVariantMap room = rooms.value(i).toMap();
            games << QVariantMap{ { QStringLiteral("set"), QString() },
                                  { QStringLiteral("name"), room.value(QStringLiteral("title")) },
                                  { QStringLiteral("room"), room.value(QStringLiteral("id")) },
                                  { QStringLiteral("joinCode"), true },
                                  { QStringLiteral("info"), room.value(QStringLiteral("info")) } };
        } else if (!rooms.isEmpty()) {
            const QVariantMap room = rooms.value(i).toMap();
            const QString host = room.value(QStringLiteral("host")).toString();
            // RetroArch Lobby's as its host named it; Online Games' and LAN
            // Games' marked with their engine (roomName()).
            QVariantMap row{ { QStringLiteral("set"), set },
                             { QStringLiteral("name"), lobby ? QStringLiteral("%1 (%2)").arg(
                                                                   room.value(QStringLiteral("title")).toString(), host)
                                                             : roomName(room) },
                             { QStringLiteral("favorite"), favorites.contains(set) },
                             { QStringLiteral("room"), room.value(QStringLiteral("id")) },
                             { QStringLiteral("host"), host } };
            if (lobby) {
                row.insert(QStringLiteral("lobby"), room);
            } else {
                row.insert(QStringLiteral("lan"), lan);
                row.insert(QStringLiteral("detail"), room.value(QStringLiteral("detail")));
                // Whether its password is asked for as it is joined.
                row.insert(QStringLiteral("password"), room.value(QStringLiteral("password")));
                row.insert(QStringLiteral("info"), room.value(QStringLiteral("info")));
                // A recomp engine's: its engine, and whether it is watched
                // rather than joined.
                if (room.value(QStringLiteral("get")).toBool())
                    row.insert(QStringLiteral("get"), true);
                if (room.contains(QStringLiteral("watch"))) {
                    row.insert(QStringLiteral("engine"), room.value(QStringLiteral("engine")));
                    row.insert(QStringLiteral("watch"), room.value(QStringLiteral("watch")));
                }
            }
            games << row;
        } else if (filter == QLatin1String("search") && i == 0) {
            games << QVariantMap{ { QStringLiteral("set"), QString() }, { QStringLiteral("search"), true },
                                  { QStringLiteral("name"), m_search.isEmpty() ? QStringLiteral("Search") : m_search } };
        } else if (unknown) {
            games << QVariantMap{ { QStringLiteral("set"), set }, { QStringLiteral("name"), m_sets.value(set) },
                                  { QStringLiteral("unknown"), true } };
        } else {
            games << QVariantMap{ { QStringLiteral("set"), set }, { QStringLiteral("name"), titleOf(set) },
                                  { QStringLiteral("favorite"), favorites.contains(set) } };
        }
    }
    return games;
}

int ArcadeBackend::filterIndex(const QString &filter, const QString &set, int room) {
    if (!isRoomFilter(filter))
        return static_cast<int>(filterSets(filter).indexOf(set));
    const QVariantList rooms = filterRooms(filter);
    if (room >= 0) {
        for (int i = 0; i < rooms.size(); ++i) {
            if (rooms.at(i).toMap().value(QStringLiteral("id")).toInt() == room)
                return i;
        }
    }
    // The room gone: its game's first, if it is one of the folder's.
    return set.isEmpty() ? -1 : static_cast<int>(roomSets(rooms).indexOf(set));
}

QVariantMap ArcadeBackend::gameDetails(const QString &set) {
    if (!m_sets.contains(set))
        return QVariantMap();
    if (isUnrecognized(set)) {
        return { { QStringLiteral("set"), set }, { QStringLiteral("name"), m_sets.value(set) },
                 { QStringLiteral("unknown"), true }, { QStringLiteral("detail"), unknownDetail(set) } };
    }
    const QStringList pictures = m_pictures->picturesOf(set);
    QVariantMap details{ { QStringLiteral("set"), set }, { QStringLiteral("name"), descriptionOf(set) },
                         { QStringLiteral("playTime"), playTimeOf(set) },
                         { QStringLiteral("pictures"), pictures },
                         { QStringLiteral("picture"), pictures.value(0) },
                         { QStringLiteral("engine"), engineOf(set) },
                         { QStringLiteral("roms"), romsDetail(set) } };
    // The engine's name, and whether it is a recomp engine's.
    details.insert(QStringLiteral("engineName"), engineName(engineOf(set)));
    const QString plays = engineOf(set);
    const bool byRecomp = recompOf(plays) != nullptr;
    details.insert(QStringLiteral("recompEngine"), byRecomp);
    // The coins put in in the game alone, none bought beforehand: a recomp
    // engine's, or RetroArch's where OSD/OS has no way in but one the network
    // would have too (feedCoins()).
    details.insert(QStringLiteral("ownCoins"),
                   byRecomp || (plays != QLatin1String("mame") && !plays.isEmpty() && !coinkey::kAvailable
                                && !libretro::privateGamepad(retroarchPath())));
    // A set a recomp engine knows that its check found a file missing or
    // not the one expected of: which, as its launcher says it, after the
    // engine's name.
    QStringList problems;
    for (const auto &engine : m_recomps) {
        if (const recomp::Verdict *verdict = recompVerdict(engine->project.id, set); verdict && !verdict->ok)
            problems << engine->project.name + QStringLiteral(": ") + verdict->problem;
        // One the version installed has no program for, which the version
        // this OSD/OS plays with brings (raiseRecomps()).
        else if (const QString here = recompSourceVersion(*engine);
                 verdict && !recompPlays(engine->project.id, set) && !here.isEmpty())
            problems << (here != engine->project.version
                             ? QStringLiteral("%1: version %2 here hasn't this game, %3 has: Settings → Arcade → %1")
                                   .arg(engine->project.name, here, engine->project.version)
                             : QStringLiteral("%1: its program for this game is missing: download it again in"
                                              " Settings → Arcade → %1").arg(engine->project.name));
    }
    if (!problems.isEmpty())
        details.insert(QStringLiteral("recomp"), problems.join(QStringLiteral(" • ")));
    const mame::Machine *machine = machineOf(set);
    if (!machine)
        return details;
    details.insert(QStringLiteral("system"), mame::systemOf(machine->sourceFile));
    details.insert(QStringLiteral("maker"), mame::makerOf(machine->manufacturer));
    details.insert(QStringLiteral("year"), machine->year);
    details.insert(QStringLiteral("players"), machine->players);
    details.insert(QStringLiteral("vertical"), machine->rotate == 90 || machine->rotate == 270);
    return details;
}

QStringList ArcadeBackend::setAndParent(const QString &set) const {
    QStringList sets{ set };
    const mame::Machine *machine = machineOf(set);
    if (machine && !machine->cloneOf.isEmpty())
        sets << machine->cloneOf;
    return sets;
}

QString ArcadeBackend::snapFolder() const {
    if (m_gamesFolder.isEmpty() || !m_folderReadable || !m_listed)
        return QString();
    return m_gamesFolder + QLatin1Char('/') + m_otherFolders.value(QStringLiteral("snap"), QStringLiteral("snap"));
}

QString ArcadeBackend::titlesFolder() const {
    if (m_gamesFolder.isEmpty() || !m_folderReadable || !m_listed)
        return QString();
    return m_gamesFolder + QLatin1Char('/') + m_otherFolders.value(QStringLiteral("titles"), QStringLiteral("titles"));
}

bool ArcadeBackend::snapWritable() const {
    const QString folder = snapFolder();
    if (folder.isEmpty())
        return false;
    // Looked at with the emulators (programs()), and again for another folder.
    Programs &kept = m_programs;
    programs();
    if (kept.snapFolder != folder) {
        kept.snapFolder = folder;
        kept.snapWritable = QFileInfo(QFileInfo::exists(folder) ? folder : m_gamesFolder).isWritable();
    }
    return kept.snapWritable;
}

// ---------------------------------------------------------------------------
// The games' pictures (ArcadePictures).

bool ArcadeBackend::recognized(const QString &set) const {
    return m_sets.contains(set) && !isUnrecognized(set);
}

QString ArcadeBackend::achievementsKeyState() const {
    return m_account->key().isEmpty() ? QStringLiteral("none")
           : m_account->keyRefused()      ? QStringLiteral("refused")
                                          : QStringLiteral("given");
}

void ArcadeBackend::wantPictures(const QString &set) {
    m_pictures->want(set);
}

QVariantMap ArcadeBackend::picturesInfo() const {
    return m_pictures->info();
}

QVariantMap ArcadeBackend::picturesProgress() const {
    return m_pictures->progress();
}

void ArcadeBackend::downloadPictures() {
    m_pictures->download();
}

QString ArcadeBackend::achievementBadge(const QString &set, int id, const QString &name, bool earned) {
    return m_pictures->badge(set, id, name, earned);
}

void ArcadeBackend::setPictureServer(const QUrl &arcadeDb) {
    m_arcadeDb->setService(arcadeDb);
}

void ArcadeBackend::setPictureSweepInterval(int ms) {
    m_pictures->setSweepInterval(ms);
}

void ArcadeBackend::setPictureRetryInterval(int ms) {
    m_pictures->setRetryInterval(ms);
}

bool ArcadeBackend::sweepingPictures() const {
    return m_pictures->sweeping();
}

// ---------------------------------------------------------------------------
// Check ROMs.

void ArcadeBackend::checkRoms() {
    if (m_romCheck->active() || m_romCheckWanted || m_gamesFolder.isEmpty())
        return;
    // Every game of the folder, as MAME knows it: one asked for before the
    // folder has been read, or while MAME is still asked about its sets,
    // waits for both, and says so (romCheckProgress()), rather than check
    // the part of them known so far and call it done.
    m_romCheckWanted = true;
    emit romCheckChanged();
    if (!m_listed && !m_reading)
        startRead();
    startRomCheck();
}

void ArcadeBackend::startRomCheck() {
    // Not yet: as the folder has been read or looked at (onRead(),
    // lookAtNames()), and as MAME has answered for the last of its sets, a
    // game or MAME's download that held it back over (resumeRomCheck()).
    if (!m_romCheckWanted || !m_listed || !m_cacheLoaded || m_looking || scanning())
        return;
    m_romCheckWanted = false;
    RomCheck::Job job;
    const bool haveMame = !mamePath().isEmpty();
    if (haveMame) {
        job.mame = mamePath();
        job.rompath = rompath();
        job.workDir = m_home;
        job.mameFrom = m_identity;
    }
    if (!m_fbneoMachines.isEmpty()) {
        job.dat = libretro::datPath(m_dataRoot);
        job.fbneoFrom = m_fbneoFrom;
    }
    for (auto it = m_sets.cbegin(); it != m_sets.cend(); ++it) {
        const QString &set = it.key();
        // Every archive, a BIOS set's too: the games take ROMs from them.
        if (!m_folders.contains(set))
            job.archives.insert(set, m_gamesFolder + QLatin1Char('/') + it.value());
        if (!romCheckable(set))
            continue;
        if (haveMame && m_machines.contains(set))
            job.mameSets << set;
        if (fbneoHas(set))
            job.fbneoSets << set;
        if (const mame::Machine *machine = machineOf(set); machine && !machine->cloneOf.isEmpty())
            job.parents.insert(set, machine->cloneOf);
    }
    // The BIOS sets of a bios folder there.
    if (const QString bios = otherFolder(QStringLiteral("bios")); !bios.isEmpty()) {
        const QFileInfoList files = QDir(bios).entryInfoList({ QStringLiteral("*.zip"), QStringLiteral("*.7z") }, QDir::Files);
        for (const QFileInfo &file : files) {
            const QString name = file.completeBaseName().toLower();
            if (!job.archives.contains(name))
                job.archives.insert(name, file.filePath());
        }
    }
    job.mameSets.sort();
    job.fbneoSets.sort();
    job.stamps = m_stamps;
    qInfo("[Arcade] Check ROMs: %lld games for MAME, %lld for FinalBurn Neo",
          static_cast<long long>(job.mameSets.size()), static_cast<long long>(job.fbneoSets.size()));
    // MAME's part waits for a game or MAME's download to end.
    m_romCheck->start(job, !mameMayRun());
}

void ArcadeBackend::resumeRomCheck() {
    // One asked for while MAME was still asked about the sets.
    startRomCheck();
    if (!m_scan && mameMayRun())
        m_romCheck->resume();
}

void ArcadeBackend::resumeMame() {
    if (!m_scan && !m_toAsk.isEmpty())
        scanNext();
    resumeRomCheck();
    // An engine's download that waited for the game, which may never have
    // started.
    QTimer::singleShot(0, this, &ArcadeBackend::startWaitingRecomp);
}

void ArcadeBackend::romCheckDone(const romcheck::Results &results) {
    m_roms = results;
    int complete = 0;
    int incomplete = 0;
    for (auto it = m_roms.sets.cbegin(); it != m_roms.sets.cend(); ++it) {
        if (romsIncomplete(it.key())) {
            ++incomplete;
            const QStringList missing = it->mameMissing.isEmpty() ? it->fbneoMissing : it->mameMissing;
            qInfo("[Arcade] Check ROMs: %s is incomplete%s%s", qPrintable(it.key()),
                  missing.isEmpty() ? "" : ": ", qPrintable(missing.join(QStringLiteral(", "))));
        } else if (it->mame == 1 || it->fbneo == 1) {
            ++complete;
        }
    }
    qInfo("[Arcade] Check ROMs: %s, %d whole for an engine, %d incomplete",
          qPrintable(m_romCheck->progress().value(QStringLiteral("result")).toString()), complete, incomplete);
    // Off the app's thread, as games.json is.
    const QByteArray json = romcheck::toJson(m_roms);
    const QString path = m_home + QStringLiteral("/romcheck.json");
    m_pictureSaves.start([json, path, home = m_home] {
        QDir().mkpath(home);
        writeFileAtomically(path, json);
    });
    invalidate();
    emit gamesChanged();
    emit romCheckChanged();
}

QVariantMap ArcadeBackend::romCheckProgress() const {
    // One asked for that waits for the folder and MAME's answers: under way
    // and held, with nothing of the last one's.
    if (m_romCheckWanted)
        return { { QStringLiteral("active"), true }, { QStringLiteral("stage"), QStringLiteral("Archives") },
                 { QStringLiteral("done"), 0 }, { QStringLiteral("total"), 0 },
                 { QStringLiteral("held"), true }, { QStringLiteral("result"), QString() } };
    return m_romCheck->progress();
}

bool ArcadeBackend::romCheckable(const QString &set) const {
    if (isUnrecognized(set))
        return false;
    const mame::Machine *machine = machineOf(set);
    return !machine || machine->isGame();
}

const romcheck::State *ArcadeBackend::romStateOf(const QString &set) const {
    const auto it = m_roms.sets.constFind(set);
    if (it == m_roms.sets.constEnd())
        return nullptr;
    for (auto file = it->family.cbegin(); file != it->family.cend(); ++file) {
        if (m_stamps.value(file.key()) != file.value())
            return nullptr;
    }
    return &it.value();
}

int ArcadeBackend::mameRoms(const QString &set) const {
    const romcheck::State *state = romStateOf(set);
    return state && !m_roms.mame.isEmpty() && m_roms.mame == m_identity ? state->mame : 0;
}

int ArcadeBackend::fbneoRoms(const QString &set) const {
    const romcheck::State *state = romStateOf(set);
    return state && !m_roms.fbneo.isEmpty() && m_roms.fbneo == m_fbneoFrom ? state->fbneo : 0;
}

bool ArcadeBackend::mameWorks(const QString &set) const {
    const auto machine = m_machines.constFind(set);
    return machine == m_machines.constEnd() || machine->status != QLatin1String("preliminary");
}

bool ArcadeBackend::fbneoWorks(const QString &set) const {
    const auto machine = m_fbneoMachines.constFind(set);
    return machine == m_fbneoMachines.constEnd() || machine->status != QLatin1String("preliminary");
}

bool ArcadeBackend::romsIncomplete(const QString &set) const {
    const int mame = mameRoms(set);
    const int fbneo = fbneoRoms(set);
    if (mame == 0 && fbneo == 0)
        return false;
    // Not whole where it was checked, and not known to the other engine.
    const bool notMame = mame == -1 || (mame == 0 && mameLacks(set));
    const bool notFbneo = fbneo == -1 || (fbneo == 0 && !fbneoHas(set));
    return notMame && notFbneo;
}

QString ArcadeBackend::romsDetail(const QString &set) const {
    const romcheck::State *state = romStateOf(set);
    const int mame = mameRoms(set);
    const int fbneo = fbneoRoms(set);
    if (!state || (mame != -1 && fbneo != -1))
        return QString();
    const auto files = [](const QStringList &missing) {
        return missing.isEmpty() ? QStringLiteral("Files") : missing.size() == 1 ? QStringLiteral("1 File")
                                                                                 : QStringLiteral("%1 Files").arg(missing.size());
    };
    // (a recomp engine's game: missing for MAME, which it doesn't need)
    if (romsIncomplete(set) && recompFor(set).isEmpty()) {
        const QStringList missing = mame == -1 ? state->mameMissing : state->fbneoMissing;
        return files(missing) + QStringLiteral(" Missing");
    }
    if (mame == -1)
        return files(state->mameMissing) + QStringLiteral(" Missing for MAME");
    return files(state->fbneoMissing) + QStringLiteral(" Missing for FinalBurn Neo");
}

QVariantMap ArcadeBackend::romCheckInfo() const {
    int games = 0;
    int complete = 0;
    int fbneoOnly = 0;
    int mameOnly = 0;
    int incomplete = 0;
    int unchecked = 0;
    for (auto it = m_sets.cbegin(); it != m_sets.cend(); ++it) {
        const QString &set = it.key();
        if (!romCheckable(set))
            continue;
        ++games;
        const int mame = mameRoms(set);
        const int fbneo = fbneoRoms(set);
        if (mame == 0 && fbneo == 0)
            ++unchecked;
        else if (romsIncomplete(set))
            ++incomplete;
        else if (mame == -1)
            ++fbneoOnly;
        else if (fbneo == -1)
            ++mameOnly;
        else
            ++complete;
    }
    return { { QStringLiteral("checked"), m_roms.checked.isValid() ? m_roms.checked.toString(Qt::ISODate) : QString() },
             { QStringLiteral("games"), games },
             { QStringLiteral("complete"), complete },
             { QStringLiteral("fbneoOnly"), fbneoOnly },
             { QStringLiteral("mameOnly"), mameOnly },
             { QStringLiteral("incomplete"), incomplete },
             { QStringLiteral("unchecked"), unchecked } };
}

// What an engine looks for a set as, which a file named in capitals isn't.
QString ArcadeBackend::looksForLowerCase(const QString &engine, const QString &set) const {
    return QStringLiteral("%1 looks for %2, in lower case").arg(engine, mameFileName(set));
}

QString ArcadeBackend::mameFileName(const QString &set) const {
    return m_folders.contains(set) ? set
                                   : set + QLatin1Char('.') + QFileInfo(m_sets.value(set)).suffix().toLower();
}

QString ArcadeBackend::unknownDetail(const QString &set) const {
    if (!mame::isShortName(set))
        return QStringLiteral("Not the name of a set MAME knows\nA set is named as MAME names its game: pacman.zip");
    if (m_misnamed.contains(set))
        return looksForLowerCase(QStringLiteral("MAME"), set) + QStringLiteral("\nRename the file to ") + mameFileName(set);
    // FinalBurn Neo has it, but not as a folder of files.
    if (m_fbneoMachines.contains(set))
        return QStringLiteral("MAME has no game called %1\nFinalBurn Neo has it, but plays a zip or a 7z, not a folder").arg(set);
    // A recomp engine that is here has it, but not of these files: what its
    // check says of them (a hack's without the set of the game it is made of).
    for (const auto &engine : m_recomps) {
        const recomp::Verdict *verdict = recompVerdict(engine->project.id, set);
        if (const recomp::Game *game = verdict && !verdict->ok ? recompCatalog(engine->project.id).gameOf(set) : nullptr)
            return QStringLiteral("%1, for %2\n%3").arg(game->name, engine->project.name, verdict->problem);
    }
    if (!m_fbneoMachines.isEmpty())
        return QStringLiteral("Neither MAME nor FinalBurn Neo has a game called %1\nIts set may be for another version of MAME")
            .arg(set);
    return QStringLiteral("MAME has no game called %1\nIts set may be for another version of MAME").arg(set);
}

QStringList ArcadeBackend::listedSets(const QString &list) const {
    QStringList sets;
    if (!m_appCore)
        return sets;
    const QVariantList stored = m_appCore->get_list(kModuleId, list);
    for (const QVariant &v : stored) {
        const QString path = v.toMap().value(QStringLiteral("path")).toString();
        if (path.startsWith(QLatin1String("game:")))
            sets << path.mid(5);
    }
    return sets;
}

void ArcadeBackend::startFilterOptions() {
    // Once the folder and games.json have been read (Settings opened before
    // the list ever was): the filters are made of them.
    afterRead([this] {
        // In the order the screen goes round them (filters()): All Games;
        // Favorites and Recently Played whether or not they hold a game yet;
        // with LAN Play on LAN Games, and with Online Play on Online Games
        // and RetroArch's lobby, which may have no room; the lists made of
        // what each game is (madeSets()); then the places.
        const auto option = [](const QString &id, const QString &label) {
            return QVariantMap{ { QStringLiteral("id"), id }, { QStringLiteral("label"), label } };
        };
        QVariantList options{ option(QStringLiteral("all"), QStringLiteral("All Games")) };
        for (const bool own : { true, false }) {
            if (!own) {
                if (m_lanPlay)
                    options << option(QStringLiteral("lan"), QStringLiteral("LAN Games"));
                if (m_onlinePlay)
                    options << option(QStringLiteral("online"), QStringLiteral("Online Games"))
                            << option(QStringLiteral("lobby"), QStringLiteral("RetroArch Lobby"));
            }
            for (const auto &[id, label] : kLists) {
                if (ownList(QLatin1String(id)) == own && menuShows(QLatin1String(id)))
                    options << option(QLatin1String(id), QLatin1String(label));
            }
        }
        // TAD reComp's games and each recomp engine's.
        for (const auto &[id, name] : engineLists()) {
            if (menuShows(id))
                options << option(id, name);
        }
        const QVariantList places = placeFilters();
        for (const QVariant &v : places) {
            const QVariantMap place = v.toMap();
            options << QVariantMap{ { QStringLiteral("id"), place.value(QStringLiteral("id")) },
                                    { QStringLiteral("label"), place.value(QStringLiteral("name")) } };
        }
        emit dynamicOptionsReady(QStringLiteral("start_filter"), options);
    });
}

void ArcadeBackend::menuFilterOptions() {
    afterRead([this] {
        const auto heading = [](const QString &label) {
            return QVariantMap{ { QStringLiteral("label"), label }, { QStringLiteral("heading"), true } };
        };
        const auto choice = [](const QString &id, const QString &label) {
            return QVariantMap{ { QStringLiteral("id"), id }, { QStringLiteral("label"), label },
                                { QStringLiteral("default"), shownByDefault(id) } };
        };
        // The lists whether or not they hold a game yet.
        QVariantList options{ heading(QStringLiteral("Lists")) };
        for (const auto &[id, label] : kLists)
            options << choice(QLatin1String(id), QLatin1String(label));
        // TAD reComp's games and each recomp engine's.
        for (const auto &[id, name] : engineLists())
            options << choice(id, name);
        options << choice(QLatin1String(kUnknown.first), QLatin1String(kUnknown.second));
        for (const auto &[kind, label] : kKinds) {
            const QString k = QLatin1String(kind);
            const QList<std::pair<QString, QString>> sorted = index().sorted.value(k);
            // No genres for the want of catver.ini: why, in their place.
            if (sorted.isEmpty() && k == QLatin1String("genres") && m_genresFrom.isEmpty()
                && (m_genresReply || !m_genresMessage.isEmpty())) {
                options << QVariantMap{ { QStringLiteral("label"), QLatin1String(label) }, { QStringLiteral("note"), true },
                                        { QStringLiteral("value"), m_genresReply ? QStringLiteral("Downloading")
                                                                                 : QStringLiteral("Not Downloaded") },
                                        { QStringLiteral("help"), m_genresReply
                                              ? QStringLiteral("The list of genres is being downloaded: they are here once it is")
                                              : m_genresMessage } };
            }
            if (sorted.isEmpty())
                continue;
            options << heading(QLatin1String(label));
            for (const auto &[place, name] : sorted)
                options << choice(k + QLatin1Char('/') + place, name);
        }
        emit dynamicOptionsReady(QStringLiteral("menu_filters"), options);
    });
}

void ArcadeBackend::regionOptions() {
    QVariantList options;
    for (const mame::Region &region : mame::regions())
        options << QVariantMap{ { QStringLiteral("id"), region.id }, { QStringLiteral("label"), region.name } };
    emit dynamicOptionsReady(QStringLiteral("regions"), options);
}

void ArcadeBackend::startupGameOptions() {
    // The favorites, by their titles as they were put there: the app's
    // startup favourite is one of them.
    QList<std::pair<QString, QString>> games;   // the name, the set
    const QVariantList favorites = m_appCore ? m_appCore->get_list(kModuleId, QStringLiteral("favorites")) : QVariantList();
    for (const QVariant &v : favorites) {
        const QVariantMap entry = v.toMap();
        const QString path = entry.value(QStringLiteral("path")).toString();
        if (!path.startsWith(QLatin1String("game:")))
            continue;
        const QString set = path.mid(5);
        // One put there without a title (OSD/OS Setup's, an import, before
        // MAME had said what it is): MAME's.
        QString name = entry.value(QStringLiteral("name")).toString();
        if (name.isEmpty())
            name = descriptionOf(set);
        games.append({ mame::titleOf(name), set });
    }
    std::sort(games.begin(), games.end(), [](const auto &a, const auto &b) {
        return a.first.compare(b.first, Qt::CaseInsensitive) < 0;
    });
    QVariantList options{ QVariantMap{ { QStringLiteral("id"), QString() }, { QStringLiteral("label"), QStringLiteral("None") } } };
    for (const auto &[name, set] : std::as_const(games))
        options << QVariantMap{ { QStringLiteral("id"), set }, { QStringLiteral("label"), name } };
    emit dynamicOptionsReady(QStringLiteral("play_at_startup"), options);
}

void ArcadeBackend::onlineNameOptions() {
    const QString name = nickname(m_lanPlay);
    emit dynamicOptionsReady(QStringLiteral("online_name"),
                             QVariantList{ QVariantMap{ { QStringLiteral("id"), name },
                                                        { QStringLiteral("label"), name } } });
}

void ArcadeBackend::machineCapabilities() {
    QVariantList capabilities;
    if (m_board != board::Family::Other)
        capabilities << QStringLiteral("raspberry_pi");
    if (ownModeUnavailable().isEmpty())
        capabilities << QStringLiteral("own_video_mode");
    // Settings → Arcade → a recomp engine's row, where its project has a
    // release (and the app has the list of the sets it plays):
    // "recomp_<its id>".
    for (const auto &engine : m_recomps) {
        if (recompOffered(*engine))
            capabilities << QStringLiteral("recomp_") + engine->project.id;
    }
    emit dynamicOptionsReady(QStringLiteral("_capabilities"), capabilities);
}

// ---------------------------------------------------------------------------
// The original screen's tree.

QVariantList ArcadeBackend::folders(const QString &kind) const {
    QVariantList list;
    const QList<std::pair<QString, QString>> sorted = index().sorted.value(kind);
    for (const auto &[place, name] : sorted)
        list << folder(name, kind + QLatin1Char('/') + place);
    return list;
}

QVariantMap ArcadeBackend::gameEntry(const QString &set) const {
    const mame::Machine *machine = machineOf(set);
    QStringList detail;
    if (machine) {
        // How well it plays in the engine whose word that is.
        const QString engine = m_machines.contains(set) ? QStringLiteral("MAME") : QStringLiteral("FinalBurn Neo");
        if (!machine->year.isEmpty())
            detail << machine->year;
        if (!machine->manufacturer.isEmpty())
            detail << machine->manufacturer;
        if (machine->players > 0)
            detail << (machine->players == 1 ? QStringLiteral("1 player")
                                             : QStringLiteral("%1 players").arg(machine->players));
        if (machine->status == QLatin1String("preliminary"))
            detail << QStringLiteral("Not working in ") + engine;
        else if (machine->status == QLatin1String("imperfect"))
            detail << QStringLiteral("Imperfect in ") + engine;
    }
    detail << m_sets.value(set);
    return { { QStringLiteral("name"), descriptionOf(set) },
             { QStringLiteral("path"), QStringLiteral("game:") + set },
             { QStringLiteral("isFolder"), false },
             { QStringLiteral("game"), set },
             { QStringLiteral("detail"), detail.join(QLatin1Char('\n')) } };
}

QVariant ArcadeBackend::gameEntries(const QStringList &sets) const {
    // Made as the tree reads them: a library's thousands of games, all at
    // once, held the menus up.
    return RowList::made(int(sets.size()), [this, sets](int i) { return gameEntry(sets.at(i)); },
                         { QStringLiteral("name"), QStringLiteral("path") },
                         [this, sets](int i, const QString &key) -> QVariant {
        const QString &set = sets.at(i);
        return key == QLatin1String("name") ? descriptionOf(set) : QStringLiteral("game:") + set;
    });
}

QVariantMap ArcadeBackend::unknownEntry(const QString &set) const {
    return { { QStringLiteral("name"), m_sets.value(set) },
             { QStringLiteral("path"), QStringLiteral("unknown:") + set },
             { QStringLiteral("isFolder"), false },
             { QStringLiteral("kind"), QStringLiteral("unknown") },
             { QStringLiteral("detail"), unknownDetail(set) } };
}

QVariantList ArcadeBackend::listEntries(const QString &list) const {
    QVariantList entries;
    const QStringList sets = listedSets(list);
    for (const QString &set : sets) {
        // Those still in the folder, as MAME says they are now, and games as
        // the Arcade screen's lists have them (not a bootleg Hide Hacks and
        // Bootlegs leaves out, nor a set Regions does).
        if (isGame(set))
            entries << gameEntry(set);
    }
    return entries;
}

QVariant ArcadeBackend::requestEntries(const QString &path) {
    // To be listed again should what it holds change.
    m_shown.insert(path);
    if (path == QLatin1String("recent") || path == QLatin1String("favorites"))
        return listEntries(path);
    // The rooms once the lobby has been read (refreshRooms()), or the local
    // network asked (refreshLanRooms()).
    if (path == QLatin1String("online")) {
        if (!m_roomsRead) {
            refreshRooms();
            return QVariant();
        }
        return roomEntries();
    }
    if (path == QLatin1String("lan")) {
        if (!m_lan->asked()) {
            refreshLanRooms();
            return QVariant();
        }
        return lanRoomEntries();
    }
    // Online Games and LAN Games first, with Online Play and LAN Play on,
    // and FinalBurn Neo or a recomp engine that plays so; LAN Games also
    // with one that a game hosted there could bring (getLanGame()), or a game
    // hosted there in one that can't be had here.
    QVariantList top;
    const bool fbneo = (m_onlinePlay || m_lanPlay) && fbneoReady();
    if (m_onlinePlay && (fbneo || recompPlaysNet(false)))
        top << folder(QStringLiteral("Online Games"), QStringLiteral("online"));
    if (m_lanPlay && (fbneo || recompPlaysNet(true) || canGetLanEngine() || !lanRooms().isEmpty()))
        top << folder(QStringLiteral("LAN Games"), QStringLiteral("lan"));
    if (listHeld()) {
        // The lists at once; the rest once MAME has said what the sets are.
        if (path == QLatin1String("top"))
            return top << folder(QStringLiteral("Recently Played"), QStringLiteral("recent"))
                       << folder(QStringLiteral("Favorites"), QStringLiteral("favorites"));
        return QVariant();
    }
    const Index &games = index();
    if (path == QLatin1String("top")) {
        if (!games.games.isEmpty()) {
            top << folder(QStringLiteral("Recently Played"), QStringLiteral("recent"))
                << folder(QStringLiteral("Favorites"), QStringLiteral("favorites"))
                << QVariantMap{ { QStringLiteral("name"), QStringLiteral("Search") },
                                { QStringLiteral("path"), QStringLiteral("search") },
                                { QStringLiteral("isFolder"), false },
                                { QStringLiteral("kind"), QStringLiteral("search") } }
                << folder(QStringLiteral("All Games"), QStringLiteral("all"));
            // TAD reComp's games and each recomp engine's, with a game on
            // them.
            for (const auto &[id, name] : engineLists()) {
                if (!madeSets(id).isEmpty())
                    top << folder(name, id);
            }
            // Only with what MAME said of them.
            for (const auto &[kind, name] : { std::pair{ "players", "Players" }, std::pair{ "years", "Years" },
                                              std::pair{ "makers", "Makers" } }) {
                if (!games.places.value(QLatin1String(kind)).isEmpty())
                    top << folder(QLatin1String(name), QLatin1String(kind));
            }
        }
        if (!games.unknown.isEmpty())
            top << folder(QLatin1String(kUnknown.second), QLatin1String(kUnknown.first));
        return top;
    }
    if (path == QLatin1String("all"))
        return gameEntries(games.games);
    if (isEngineList(path) || recompOf(path))
        return gameEntries(madeSets(path));
    // Found as the Arcade screen's Search finds them; nothing for no words.
    if (path.startsWith(QLatin1String("search/"))) {
        const QString words = path.mid(7);
        return gameEntries(searchable(words).isEmpty() ? QStringList() : searchSets(words));
    }
    for (const char *kind : kFolderKinds) {
        const QString k = QLatin1String(kind);
        if (path == k)
            return folders(k);
        if (path.startsWith(k + QLatin1Char('/')))
            return gameEntries(games.places.value(k).value(path.mid(k.size() + 1)));
    }
    if (path == QLatin1String("unknown")) {
        QVariantList unknown;
        for (const QString &set : games.unknown)
            unknown << unknownEntry(set);
        return unknown;
    }
    return QVariantList();
}

// ---------------------------------------------------------------------------
// How long each game has been played.

qint64 ArcadeBackend::playTimeOf(const QString &set) {
    if (!m_playTimeLoaded) {
        m_playTimeLoaded = true;
        const QString path = m_home + QStringLiteral("/playtime.json");
        QJsonObject times;
        QString why;
        if (!filetext::readJsonObject(path, &times, &why) && !why.isEmpty())
            qWarning("[Arcade] %s: %s", qPrintable(path), qPrintable(why));
        for (auto it = times.constBegin(); it != times.constEnd(); ++it)
            m_playTime.insert(it.key(), static_cast<qint64>(it.value().toDouble()));
    }
    return m_playTime.value(set);
}

void ArcadeBackend::addPlayTime(const QString &set, qint64 seconds) {
    if (seconds <= 0)
        return;
    m_playTime.insert(set, playTimeOf(set) + seconds);
    QJsonObject times;
    for (auto it = m_playTime.constBegin(); it != m_playTime.constEnd(); ++it)
        times.insert(it.key(), static_cast<double>(it.value()));
    // Off the app's thread, as games.json is (saveCache()): this runs as a
    // game ends, before the menus are back, and a write that waits for the
    // card takes tens to hundreds of milliseconds on one. In order, the
    // newest last (m_pictureSaves is one thread, waited for as the backend
    // goes).
    const QByteArray json = QJsonDocument(times).toJson(QJsonDocument::Compact);
    m_pictureSaves.start([home = m_home, json] {
        QDir().mkpath(home);
        if (!writeFileAtomically(home + QStringLiteral("/playtime.json"), json))
            qWarning("[Arcade] The play times could not be saved");
    });
}

// ---------------------------------------------------------------------------
// Playing.

bool ArcadeBackend::running() const {
    return m_launcher->isBusy() || m_pendingJoin.has_value() || m_pendingCopy.has_value();
}

QString ArcadeBackend::output() const {
    return m_launcher->outputText();
}

QString ArcadeBackend::otherFolder(const QString &name) const {
    const QString folder = m_gamesFolder + QLatin1Char('/') + m_otherFolders.value(name, name);
    return QFileInfo(folder).isDir() ? folder : QString();
}

QString ArcadeBackend::rompath() const {
    // BIOS sets beside the games, or in a bios folder there.
    const QString bios = otherFolder(QStringLiteral("bios"));
    return bios.isEmpty() ? m_gamesFolder : m_gamesFolder + QLatin1Char(';') + bios;
}

QString ArcadeBackend::pluginsPath() const {
    return mame::pluginsFolder(mamePath());
}

QString ArcadeBackend::ownFolder() const {
    const QFileInfo program(mamePath());
    if (!program.exists())
        return QString();
    // Where it really is first: bin/mame may be a link to it.
    for (const QString &dir : { QFileInfo(program.canonicalFilePath()).absolutePath(), program.absolutePath() }) {
        if (QFileInfo(dir + QStringLiteral("/bgfx")).isDir() || QFileInfo(dir + QStringLiteral("/plugins")).isDir())
            return dir;
    }
    return QString();
}

bool ArcadeBackend::play(const QString &name, int credits) {
    // What is there now, not a moment ago.
    forgetPrograms();
    m_lastError.clear();
    if (running()) {
        m_lastError = QStringLiteral("A game is still running");
        return false;
    }
    if (const QString engine = engineOf(name); engine == QLatin1String("fbneo") || engine == QLatin1String("tadrecomp"))
        return playRetroArch(name, libretro::Launch::Netplay::None, QString(), -1, 0, libretro::Launch::Layout::Classic,
                             engine == QLatin1String("fbneo") ? libretro::Core::FbNeo : libretro::Core::Tad, credits);
    if (const RecompEngine *engine = recompOf(engineOf(name)))
        return playRecomp(name, *engine, RecompNet());
    // Not beside MAME's download, which puts its MAME in the folder this one
    // may run from (mameMayRun()): FinalBurn Neo's games play meanwhile.
    if (m_mameInstaller->running()) {
        m_lastError = QStringLiteral("MAME is still downloading");
        return false;
    }
    const QString program = mamePath();
    if (program.isEmpty()) {
        m_lastError = QStringLiteral("MAME is not installed");
        return false;
    }
    // Only a set MAME may have a game of: a name that is one can't be taken
    // for one of MAME's options either.
    if (!mame::isShortName(name)) {
        m_lastError = QStringLiteral("MAME has no game called ") + name;
        return false;
    }
    // A set not in the folder as it was read (a startup favourite, before
    // it has been): looked for by itself, by the names MAME opens it by.
    const QString inFolder = m_gamesFolder + QLatin1Char('/') + name;
    if (!m_sets.contains(name) && !QFileInfo(inFolder + QStringLiteral(".zip")).isFile()
        && !QFileInfo(inFolder + QStringLiteral(".7z")).isFile() && !QFileInfo(inFolder).isDir()) {
        m_lastError = QStringLiteral("The game is no longer in the games folder");
        return false;
    }
    if (m_misnamed.contains(name)) {
        m_lastError = looksForLowerCase(QStringLiteral("MAME"), name) + QStringLiteral(": rename the file to ") + mameFileName(name);
        return false;
    }

    // MAME's keeping, and the players as Settings → Controls has them now,
    // with their Arcade Buttons.
    for (const char *dir : { "cfg", "nvram", "ctrlr" })
        QDir().mkpath(m_home + QLatin1Char('/') + QLatin1String(dir));
    // The difficulty chosen in its options (difficultyChoices()), set in the
    // game's own cfg file, which MAME reads as it starts and keeps; a game
    // never set leaves the file as it is, as MAME's own menu set it.
    if (m_difficulties.contains(name)) {
        const mame::Machine *machine = machineOf(name);
        if (machine && machine->difficulty.isValid()) {
            const QString path = m_home + QStringLiteral("/cfg/") + name + QStringLiteral(".cfg");
            QFile cfg(path);
            const QByteArray before = cfg.open(QIODevice::ReadOnly) ? cfg.read(4 * 1024 * 1024) : QByteArray();
            cfg.close();
            const QByteArray after = mame::withDip(before, name, machine->difficulty,
                                                   machine->difficulty.valueOf(m_difficulties.value(name).toString()));
            // MAME's own file, which keeps what was set in its menus too
            // (the keys, the other switches): left alone where the switch
            // is as chosen in it already, as it is from the second start on,
            // and otherwise written whole or not at all. Written in place,
            // the power going would leave it cut short, and all of that
            // lost with it.
            if (after != before && !writeFileAtomically(path, after))
                qWarning("[Arcade] The difficulty couldn't be set in %s", qPrintable(path));
        }
    }
    QList<QStringList> arcade;
    const bool many = manyButtons(name);
    const QList<controllers::ArcadeBinds> players = controllers::playerArcade();
    for (const controllers::ArcadeBinds &binds : players)
        arcade << binds.mameFor(many);
    // Each player's pad as MAME names it: by SDL's GUID through its sdlgame
    // provider, on Windows by XInput's slot or DirectInput's product
    // (winhybrid), each provider asked for by name below.
#ifdef Q_OS_WIN
    const bool windows = true;
    const QString provider = QStringLiteral("winhybrid");
#else
    const bool windows = false;
    const QString provider = QStringLiteral("sdlgame");
#endif
    const QStringList guids = controllers::playerGuids();
    const QList<mame::PadDevice> devices = mame::padDevices(guids, windows, windows ? mame::xinputSlots() : QList<mame::XInputSlot>());
    QStringList deviceIds;
    for (int p = 0; p < devices.size(); ++p) {
        const mame::PadDevice &device = devices.at(p);
        deviceIds << device.id;
        if (device.ownButtons && !arcade.value(p).isEmpty()) {
            arcade[p].clear();
            qInfo("[Arcade] MAME: player %d's pad is a DirectInput one, whose buttons MAME numbers as the pad does: "
                  "its Game Buttons are MAME's own", p + 1);
        } else if (device.xinputArcade && p < arcade.size()) {
            arcade[p] = mame::xinputArcadeInputs(arcade.at(p));
        }
        if (device.byOrder)
            qInfo("[Arcade] MAME: player %d's pad goes where MAME's order puts it: MAME names it in a way OSD/OS "
                  "can't tell", p + 1);
    }
    // What was bound in MAME's own menu (its cfg files) comes before the
    // controller file, so before the players' Game Buttons.
    for (const QString &cfgName : { QStringLiteral("default"), name }) {
        QFile cfg(m_home + QStringLiteral("/cfg/") + cfgName + QStringLiteral(".cfg"));
        const QStringList bound = cfg.open(QIODevice::ReadOnly) ? mame::boundPorts(cfg.read(4 * 1024 * 1024)) : QStringList();
        if (!bound.isEmpty())
            qInfo("[Arcade] MAME: %s binds %s in MAME's own Input settings, which come before the players' Game "
                  "Buttons", qPrintable(cfg.fileName()), qPrintable(bound.join(QStringLiteral(", "))));
    }
    // MAME takes the pads that are there as it starts, not one that comes
    // later.
    for (int p = 0; p < players.size(); ++p) {
        if (players.at(p).away)
            qInfo("[Arcade] MAME: player %d's pad (%s) isn't connected: MAME takes only the pads there as a game "
                  "starts", p + 1, qPrintable(players.at(p).name));
    }
    // The files made for each game (this one, the credits' script, FinalBurn
    // Neo's info and config below) are written in place, without a wait for
    // the card each.
    if (!writeFileAnew(m_home + QStringLiteral("/ctrlr/osdos.cfg"),
                       mame::controllerConfig(deviceIds, arcade).toUtf8())) {
        m_lastError = QStringLiteral("MAME's controller file could not be written");
        return false;
    }
    // What each player plays with.
    qInfo("[Arcade] %s", qPrintable(controllers::playersLogLine(QStringLiteral("MAME"), provider, many, arcade, deviceIds)));

    QStringList args{ name,
                      QStringLiteral("-rompath"), rompath(),
                      QStringLiteral("-homepath"), m_home };
    for (const auto &[option, dir] : kOutputs)
        args << QLatin1String(option) << m_home + QLatin1Char('/') + QLatin1String(dir);
    args << QStringLiteral("-ctrlrpath") << m_home + QStringLiteral("/ctrlr")
         << QStringLiteral("-ctrlr") << QStringLiteral("osdos")
         << QStringLiteral("-joystickprovider") << provider
         << QStringLiteral("-skip_gameinfo");
    // The link boards of the games that have one (CPS-2's Communication
    // setting, Model 1/2/3, System 32 and others) listen on this machine
    // alone: MAME's default is every address, and OSD/OS links no two
    // machines through MAME. Both MAMEs it runs with (0.276 and Homebrew's
    // newer one) know the option.
    args << QStringLiteral("-comm_localhost") << QStringLiteral("127.0.0.1");
    // The sounds some early games play from recordings (Donkey Kong's,
    // Space Invaders'), in a samples folder beside the games.
    const QString samples = otherFolder(QStringLiteral("samples"));
    if (!samples.isEmpty())
        args << QStringLiteral("-samplepath") << samples;
    // The hiscore plugin keeps each game's table in <data>/arcade/hiscore,
    // for those that forget it at power-off (most of the early ones).
    if (m_highScores) {
        const QString plugins = pluginsPath();
        if (plugins.isEmpty())
            qWarning("[Arcade] MAME's hiscore plugin wasn't found: high scores won't be kept");
        else
            args << QStringLiteral("-pluginspath") << flatpak::insidePath(program, plugins) << QStringLiteral("-plugin")
                 << QStringLiteral("hiscore");
    }
    if (!m_video.isEmpty())
        args << QStringLiteral("-video") << m_video;
    // Emulator Video → MAME Vsync: each frame waits for the screen's
    // refresh, rather than MAME's own timer alone, which tears or judders
    // where MAME draws through KMS (mameVsync()).
    if (mameVsync())
        args << QStringLiteral("-waitvsync");
    // A screen too big or too slow for a game: 1920x1080 at 60 Hz, which
    // MAME switches the screen to in full screen only with -switchres (else
    // it draws on the mode the screen is on).
    if (const std::optional<libretro::GameMode> mode = gameMode())
        args << QStringLiteral("-switchres") << QStringLiteral("-resolution")
             << QStringLiteral("%1x%2@%3").arg(mode->size.width()).arg(mode->size.height()).arg(mode->refresh);
    // Emulator Video: the screen's shape, and the game's lines whole.
    const qsizetype screenAt = args.size();
    const QStringList screen = mame::screenArguments(m_machines.value(name), m_screenSize.height(), screenShape(),
                                                     integerScale(), m_fitScreen, monitorFor(name));
    args << screen;
    // MAME's SDL sound opens ALSA's default device on the card Settings →
    // Sound → Audio Output gives (ALSA_CARD), or the device it gives apart
    // (AUDIODEV: a PC's HDMI), both in its environment (ScriptLauncher).
    // Without a sound card that can play now (a Pi 5 whose picture goes out
    // through a JAMMA board or composite, its HDMI off, with no USB card),
    // the game is played in silence: MAME's SDL sound fails there, and
    // PortAudio, which MAME 0.276 falls back to, takes no output device for
    // one and crashes (signal 11).
    if (!AudioOutput::hasPlaybackCard())
        args << QStringLiteral("-sound") << QStringLiteral("none");
    // The credits bought on the Arcade screen, put in as the game starts,
    // and Show Stats' line, in the one script MAME takes. Without the
    // script the game still starts, with no credits and no line.
#ifdef Q_OS_LINUX
    constexpr bool readsSystem = true;   // /proc/stat and /sys
#else
    constexpr bool readsSystem = false;
#endif
    const QString script = mame::autobootScript(std::min(credits, kMaxCredits), m_stats != libretro::Stats::Off,
                                                m_stats == libretro::Stats::System && readsSystem);
    if (!script.isEmpty()) {
        const QString coins = m_home + QStringLiteral("/coins.lua");
        if (writeFileAnew(coins, script.toUtf8()))
            args << QStringLiteral("-autoboot_script") << coins;
        else
            qWarning("[Arcade] MAME's script could not be written: the game starts without its credits or stats");
    }

    ScriptEntry entry;
    entry.path = program;
    entry.basename = QStringLiteral("mame");
    entry.meta.name = descriptionOf(name);
    entry.meta.mode = QStringLiteral("takeover");
    // MAME is the whole run: what it leaves running (a sound server its
    // sound library started) is ended as it exits, not waited for with the
    // screen held.
    entry.meta.wait = QStringLiteral("program");
    entry.argv = args;
    // Emulator Video → Game's Own Mode: the screen on the game's lines and
    // refresh rate while it plays. Where that mode is set (the hand-off of
    // the screen sets it, and says so), MAME is told of a screen of the
    // mode's lines in place of the menu's, and is preloaded with what makes
    // its SDL keep the mode it finds; where it isn't, MAME starts with the
    // arguments above, as without the setting.
    if (const std::optional<modetest::ModeLine> mode = m_ownMode == OwnModes::On ? ownMode(name, QStringLiteral("MAME"))
                                                                                 : std::nullopt) {
        QStringList own = args.mid(0, screenAt);
        own << mame::ownModeArguments(m_machines.value(name), mode->vdisplay, screenShape(), m_fitScreen, m_video);
        own << args.mid(screenAt + screen.size());
        entry.mode = mode;
        entry.modeArgv = own;
        entry.modeEnvironment = { { QStringLiteral("LD_PRELOAD"), keepModeLibrary() } };
    }
    // A MAME of its own folder runs there, as by hand, to find its files
    // (MAME's paths are relative to where it runs) and its own mame.ini.
    // What it writes goes to <data>/arcade either way (kOutputs).
    const QString own = ownFolder();
    entry.workingDirectory = own.isEmpty() ? m_home : own;
    entry.environment = padEnvironment(m_dataRoot);
    entry.nice = GameSystem::emulatorNice();

    // MAME asked about the sets meanwhile would share the machine with the
    // game: it is stopped, and asked again once the game has ended.
    pauseScan();
    m_romCheck->pause();
    QString error;
    if (!m_launcher->start(entry, &error)) {
        m_lastError = error;
        resumeMame();
        return false;
    }
    m_playing = name;
    m_playingEngine = QStringLiteral("mame");
    m_playClock.start();
    m_gameSystem->started(false);
    m_padHold->start(controllers::padMappings(), true);
    if (!m_played) {
        m_played = true;
        emit playedChanged();
    }
    return true;
}

bool ArcadeBackend::onConsole() {
#ifdef Q_OS_LINUX
    // A desktop's program draws in its window; the console's through KMS.
    return qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qEnvironmentVariableIsEmpty("DISPLAY");
#else
    return false;
#endif
}

QStringList ArcadeBackend::connectorModes() const {
    const auto modesOf = [](const QString &dir) {
        QStringList modes;
        for (const QByteArray &line : filetext::readText(dir + QStringLiteral("/modes"), 64 * 1024).split('\n')) {
            if (!line.trimmed().isEmpty())
                modes << QString::fromLatin1(line.trimmed());
        }
        return modes;
    };
    // The preset's output, as the launcher found it ("/dev/dri/card1",
    // "HDMI-A-1").
    const QString device = QFileInfo(qEnvironmentVariable("OSDOS_DRM_DEVICE")).fileName();
    const QString connector = qEnvironmentVariable("OSDOS_DRM_CONNECTOR");
    if (device.startsWith(QLatin1String("card")) && !connector.isEmpty() && !connector.contains(QLatin1Char('/')))
        return modesOf(m_drmFolder + QLatin1Char('/') + device + QLatin1Char('-') + connector);
    // Else the first with a screen plugged in, as RetroArch takes it.
    QStringList dirs = QDir(m_drmFolder).entryList({ QStringLiteral("card*-*") }, QDir::Dirs | QDir::NoDotAndDotDot,
                                                    QDir::Name);
    for (const QString &dir : std::as_const(dirs)) {
        const QString path = m_drmFolder + QLatin1Char('/') + dir;
        if (filetext::readText(path + QStringLiteral("/status"), 64).trimmed() == "connected")
            return modesOf(path);
    }
    return {};
}

std::optional<libretro::GameMode> ArcadeBackend::gameMode() const {
    if (!onConsole() || (m_board != board::Family::Pi4 && m_board != board::Family::Pi5))
        return std::nullopt;
    const std::optional<libretro::GameMode> mode = libretro::gameMode(m_screenSize, m_screenRefresh, m_tube,
                                                                      connectorModes());
    if (mode)
        qInfo("arcade: the screen is %dx%d at %g Hz: the game asks for %dx%d at %d Hz", m_screenSize.width(),
              m_screenSize.height(), m_screenRefresh, mode->size.width(), mode->size.height(), mode->refresh);
    return mode;
}

bool ArcadeBackend::mameVsync() const {
    if (m_mameVsync == QLatin1String("On"))
        return true;
    if (m_mameVsync == QLatin1String("Off"))
        return false;
    // Auto: where MAME draws through KMS on a Raspberry Pi 4 or 5, or on a PC
    // (x86_64 or arm64, as the image for PCs), whose GPUs (i915, amdgpu) take
    // SDL's flips without waiting for the screen when MAME doesn't wait
    // itself, and tear.
    return onConsole() && m_board != board::Family::Pi3;
}

QString ArcadeBackend::keepModeLibrary() const {
    const QString path = m_keepModeLibrary.isEmpty()
                             ? QCoreApplication::applicationDirPath() + QStringLiteral("/osdos_keepmode.so")
                             : m_keepModeLibrary;
    return QFileInfo(path).isFile() ? path : QString();
}

// The slowest pixel clock a PC's graphics card is asked for: Intel's driver
// (i915) refuses one below this on VGA, and Intel's and NVIDIA's (nouveau) on
// HDMI and DVI. A mode of mame::kOwnModeWidth columns is well above it.
constexpr double kPcLeastClockMHz = 25.0;

QString ArcadeBackend::ownModeUnavailable() const {
    // A Pi 5's DPI output and a PC's graphics card take any timing at run
    // time. A Pi 3's and a Pi 4's DPI is their firmware's: whether it does is
    // found at the first mode asked for (DisplayHandoff::modesIgnored(),
    // which ownModeOf() asks).
    if (!onConsole())
        return QStringLiteral("only where OSD/OS draws on the console");
    if (m_monitor.isEmpty())
        return QStringLiteral("only on a display output for a 15 kHz arcade monitor");
    if (keepModeLibrary().isEmpty())
        return QStringLiteral("osdos_keepmode.so is not beside the app");
    return QString();
}

mame::Machine ArcadeBackend::ownModeFigures(const QString &set) const {
    if (const auto machine = m_machines.constFind(set); machine != m_machines.constEnd())
        return machine.value();
    // A set MAME doesn't know: FinalBurn Neo's list has its size and no
    // refresh rate. Its parent's, where MAME knows the parent with a screen
    // of that size and turn: the same board.
    mame::Machine listed = m_fbneoMachines.value(set);
    const auto parent = m_machines.constFind(listed.cloneOf);
    if (!listed.cloneOf.isEmpty() && parent != m_machines.constEnd() && parent->refresh > 0 && parent->screens == 1
        && parent->width == listed.width && parent->height == listed.height
        && (parent->rotate == 90 || parent->rotate == 270) == (listed.rotate == 90 || listed.rotate == 270))
        listed.refresh = parent->refresh;
    return listed;
}

mame::OwnMode ArcadeBackend::ownModeOf(const QString &set, const mame::Machine &figures, int across) const {
    mame::OwnMode own;
    own.why = m_handoff && m_handoff->modesIgnored()
                  ? QStringLiteral("this Raspberry Pi's firmware keeps the display output's mode")
                  : ownModeUnavailable();
    if (own.why.isEmpty())
        own = mame::ownModeFor(figures, m_monitor, !monitorFor(set).isEmpty(), across);
    if (own.mode && m_board == board::Family::Other && own.mode->clockMHz < kPcLeastClockMHz) {
        own.mode.reset();
        own.why = QStringLiteral("a PC's graphics card makes no picture with so few columns");
    }
    return own;
}

std::optional<modetest::ModeLine> ArcadeBackend::ownMode(const QString &set, const QString &engine,
                                                         const std::optional<mame::Machine> &figures, int across) const {
    const mame::OwnMode own = ownModeOf(set, figures ? *figures : ownModeFigures(set), across);
    // One line for each game started, whichever way it went.
    if (own.mode)
        qInfo("[Arcade] Game's own mode for %s in %s: %s asked for, from %s", qPrintable(set), qPrintable(engine),
              modetest::describe(*own.mode).c_str(), qPrintable(own.why));
    else
        qInfo("[Arcade] Game's own mode for %s in %s: none, %s", qPrintable(set), qPrintable(engine),
              qPrintable(own.why));
    return own.mode;
}

QString ArcadeBackend::relay() const {
    if (!m_relay.isEmpty())
        return m_relay;
    return zoneRelay();
}

QString ArcadeBackend::zoneRelay() const {
    QString zone = m_timeZone ? *m_timeZone : systemlocale::timeZone();
    if (zone.isEmpty() && !m_timeZone)
        zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    return libretro::relayForTimeZone(zone);
}

QString ArcadeBackend::relayServer() const {
    const QString name = relay();
    for (auto it = kRelays.cbegin(); it != kRelays.cend(); ++it) {
        if (it.value() == name)
            return it.key();
    }
    return QStringLiteral("New York");
}

void ArcadeBackend::relayServerOptions() {
    // In the row's own order, as OSD/OS Setup lists them too.
    static const char *const order[] = { "New York", "Madrid", "São Paulo", "Singapore", "Chuncheon" };
    const QString nearest = zoneRelay();
    QVariantList choices;
    for (const char *relay : order) {
        const QString name = QString::fromUtf8(relay);
        QVariantMap choice{ { QStringLiteral("id"), name }, { QStringLiteral("label"), name } };
        if (kRelays.value(name) == nearest)
            choice.insert(QStringLiteral("default"), true);
        choices << choice;
    }
    emit dynamicOptionsReady(QStringLiteral("relay_server"), choices);
}

void ArcadeBackend::setScreen(bool tube, const QSize &size, double refresh) {
    const bool other = m_tube != tube || m_screenSize != size;
    m_tube = tube;
    m_screenSize = size;
    m_screenRefresh = refresh;
    // Auto's engine may be another on it (recompDraws()).
    if (other)
        emit gamesChanged();
}

QString ArcadeBackend::screenShape() const {
    return mame::screenShapeFor(m_screenShape, m_tube, m_screenSize);
}

double ArcadeBackend::screenGlass() const {
    const QString glass = screenShape();
    return glass.isEmpty() ? 0 : glass == QLatin1String("16:9") ? 16.0 / 9.0 : 4.0 / 3.0;
}

QString ArcadeBackend::screenMonitor() const {
    const QString monitor = m_appCore ? m_appCore->get_setting(QString(), QStringLiteral("monitor")).toString()
                                      : QString();
    return mame::isTurned(monitor) ? monitor : QString();
}

QString ArcadeBackend::monitorFor(const QString &set) const {
    const QString monitor = screenMonitor();
    if (!monitor.isEmpty())
        return monitor;
    const QString own = m_monitors.value(set).toString();
    if (mame::isTurned(own))
        return own;
    return gameAspect(set) < 1.0 ? m_verticalMonitor : QString();
}

bool ArcadeBackend::integerScale() const {
    if (m_integerScale == QLatin1String("Auto"))
        return m_tube;
    return m_integerScale == QLatin1String("On");
}

double ArcadeBackend::gameAspect(const QString &set) const {
    const double listed = m_fbneoMachines.value(set).aspect;
    if (listed > 0)
        return listed;
    const mame::Machine *machine = machineOf(set);
    // A TAD reComp mod's, its set's as FinalBurn Neo's list has it.
    if (machine && machine->aspect > 0)
        return machine->aspect;
    int rotate = machine ? machine->rotate : 0;
    // Else a recomp engine's list's (Spelunkomp's CV1000 games, which
    // FinalBurn Neo hasn't).
    if (!machine) {
        if (const recomp::Game *game = recompCatalog(recompFor(set)).gameOf(set))
            rotate = game->rotate;
    }
    return rotate == 90 || rotate == 270 ? 3.0 / 4.0 : 4.0 / 3.0;
}

std::optional<QStringList> ArcadeBackend::recompTurn(const QString &engine, const QString &set) const {
    const recomp::Project *project = recompProject(engine);
    const recomp::Game *game = recompCatalog(engine).gameOf(set);
    if (!project || !game)
        return std::nullopt;
    const mame::Machine *machine = machineOf(set);
    const int rotate = game->rotate ? game->rotate : machine ? machine->rotate : 0;
    const QString monitor = monitorFor(set);
    return recomp::turnArguments(*project, rotate, monitor == mame::kTurnedRight  ? 90
                                                   : monitor == mame::kTurnedLeft ? 270
                                                                                  : 0);
}

ArcadeBackend::RecompPicture ArcadeBackend::recompPicture(const recomp::Game &game, const QString &set,
                                                         const std::optional<QStringList> &turn) const {
    // The game's turn as its list says it, else as MAME knows it: a
    // vertical game on a monitor as it is stands up on the screen, its
    // picture as many lines tall as the board's are wide, which its
    // programs fit to a screen of fewer lines where they don't do so
    // themselves (recomp::fitArguments(): Spelunkomp's Whole pixels would
    // show its middle alone).
    RecompPicture picture;
    picture.figures = ownModeFigures(set);
    // A hack or translation neither MAME nor FinalBurn Neo knows is turned as
    // the game it is made of, whose set is beside it.
    for (qsizetype i = 0; picture.figures.width <= 0 && i < game.parents.size(); ++i)
        picture.figures = ownModeFigures(game.parents.at(i));
    // (the turn known: the list's, else MAME's or FinalBurn Neo's figures)
    const bool turnKnown = game.rotate || picture.figures.width > 0;
    picture.figures.width = game.width;
    picture.figures.height = game.height;
    picture.figures.refresh = game.refresh;
    if (game.rotate)
        picture.figures.rotate = game.rotate;
    picture.figures.screens = 1;
    picture.standing = picture.figures.rotate % 180 != 0 && turn && turn->isEmpty();
    picture.across = turnKnown && !picture.standing;
    return picture;
}

std::pair<mame::Machine, int> ArcadeBackend::recompOwnFigures(const RecompPicture &picture, double glass) {
    if (!picture.standing)
        return { picture.figures, mame::kOwnModeWidth };
    mame::Machine upright = picture.figures;
    upright.rotate = 0;
    return { upright, mame::squareColumns(upright.height, glass > 0 ? glass : 4.0 / 3.0) };
}

bool ArcadeBackend::recompDraws(const QString &engine, const QString &set) const {
    const recomp::Project *project = recompProject(engine);
    const recomp::Game *game = recompCatalog(engine).gameOf(set);
    const std::optional<QStringList> turn = recompTurn(engine, set);
    if (!project || !game || !turn)
        return false;
    const double glass = screenGlass();
    if (!recomp::squeezed(*project, glass, m_screenSize))
        return true;
    // Its picture its own shape there all the same: told of the arcade
    // monitor, on other columns, or on the game's own mode (startRecomp()).
    const RecompPicture picture = recompPicture(*game, set, turn);
    if (!recompCrt(*project, *game, picture, m_screenSize).isEmpty()
        || recompColumns(*project, *game, picture).across > 0)
        return true;
    if (m_ownMode != OwnModes::On)
        return false;
    const auto [figures, across] = recompOwnFigures(picture, glass);
    return ownModeOf(set, figures, across).mode.has_value();
}

QStringList ArcadeBackend::recompCrt(const recomp::Project &project, const recomp::Game &game,
                                     const RecompPicture &picture, const QSize &mode) const {
    if (!picture.across || recompsdl::consoleEnvironment(libretro::packageLibraryFolder()).isEmpty())
        return {};
    return recomp::crtArguments(project, QSize(game.width, game.height), game.refresh, mode, m_screenRefresh);
}

ArcadeBackend::ScreenColumns ArcadeBackend::recompColumns(const recomp::Project &project, const recomp::Game &game,
                                                          const RecompPicture &picture) const {
    // Only where the output is known to take a mode: the menu's list says
    // what plays in which engine by this, and a Pi 3's or 4's may not.
    if (m_board == board::Family::Pi3 || m_board == board::Family::Pi4)
        return {};
    // Its menu squeezed, or its picture, by the screen's own columns, which
    // its programs aren't told are an arcade monitor's.
    const double glass = screenGlass();
    if (m_ownMode != OwnModes::Auto || !recomp::narrowPixels(glass, m_screenSize)
        || !(project.menu || recomp::squeezed(project, glass, m_screenSize)) || !ownModeUnavailable().isEmpty()
        || !recompCrt(project, game, picture, m_screenSize).isEmpty())
        return {};
    // 240 lines of 720 columns: 1920 of them are what its programs take.
    const QSize wide(mame::kOwnModeWidth, m_screenSize.height());
    if (const QStringList crt = recompCrt(project, game, picture, wide); !crt.isEmpty())
        return { wide.width(), crt };
    // (a PC's graphics card makes no picture with so few: kPcLeastClockMHz)
    if (m_board == board::Family::Other)
        return {};
    return { mame::squareColumns(m_screenSize.height(), glass), {} };
}

QString ArcadeBackend::engineOf(const QString &set) const {
    const QString here = listEngine(set);
    return here.isEmpty() ? engineFor(set, fbneoReady(), !mamePath().isEmpty()) : here;
}

void ArcadeBackend::setMenuList(const QString &engine) {
    if (engine == m_menuList)
        return;
    m_menuList = engine;
    emit menuListChanged();
}

void ArcadeBackend::setOpenList(const QString &list) {
    const QString engine = isEngineList(list) ? list : QString();
    if (engine == m_openList)
        return;
    m_openList = engine;
    emit openListChanged();
}

bool ArcadeBackend::tadHere(const QString &set) const {
    return libretro::tadPlays(set) && tadHas(set) && tadReady();
}

QString ArcadeBackend::listEngine(const QString &set, const std::optional<QString> &choice) const {
    const auto plays = [&](const QString &engine) {
        return engine == QLatin1String("tadrecomp") ? tadHere(set) : recompPlays(engine, set);
    };
    if (m_openList.isEmpty() || isTadMod(set) || !plays(m_openList))
        return QString();
    // One chosen that no longer plays it is Auto, as in engineFor().
    const QString chosen = choice ? *choice : m_engines.value(set).toString();
    const bool chose = chosen == QLatin1String("mame") || chosen == QLatin1String("fbneo")
                       || (!chosen.isEmpty() && plays(chosen));
    return chose ? QString() : m_openList;
}

QString ArcadeBackend::engineFor(const QString &set, bool fbneoUsable, bool haveMame,
                                 const std::optional<QString> &choice) const {
    // TAD reComp for a mod of one of its sets, which its core alone plays.
    if (isTadMod(set))
        return QStringLiteral("tadrecomp");
    // A recomp engine for a set it plays, unless MAME or FinalBurn Neo was
    // chosen for it: installed, it plays its sets natively, with their
    // training modes. The one chosen, else the first in the projects' order
    // that plays it. Chosen for a set it no longer plays (taken away, or the
    // set changed), the game goes as Auto would have it.
    const QString chosen = choice ? *choice : m_engines.value(set).toString();
    const bool recomp = chosen != QLatin1String("mame") && chosen != QLatin1String("fbneo");
    if (recomp && recompPlays(chosen, set))
        return chosen;
    // TAD reComp's core for one of its sets where it is here, as a recomp
    // engine is: natively, the board's own program. On Auto, TAD reComp's
    // programs before it where they are installed and play the set, as
    // they were downloaded to, but where they can't stand the picture up
    // on a turned monitor, which RetroArch's core turns.
    if (recomp && tadHere(set)) {
        if (chosen != QLatin1String("tadrecomp")) {
            for (const auto &engine : m_recomps) {
                const QString &id = engine->project.id;
                if (recompPlays(id, set) && recompDraws(id, set))
                    return id;
            }
        }
        return QStringLiteral("tadrecomp");
    }
    const QString emulator = emulatorFor(set, chosen, fbneoUsable, haveMame);
    if (recomp) {
        // On Auto, one whose programs can't stand the game's picture up on
        // its monitor as it is turned (recompTurn(): a game across on a
        // monitor that stays turned, a vertical one turned a way they don't
        // turn it), or would draw it far too narrow on the screen's mode
        // (recompDraws()), is passed over while MAME or FinalBurn Neo, which
        // turn and shape every picture, can play it (not where the emulator
        // itself says the game doesn't work). So is one whose programs
        // are OSD/OS's package's own (a Raspberry Pi's SF3comp, FreeBSD's and
        // OpenBSD's): they run the board's code in interpreters, at a
        // fraction of a release's speed, and are there to be chosen.
        const bool emulatorPlays = emulator == QLatin1String("fbneo")
                                       ? fbneoUsable && fbneoHas(set) && fbneoRoms(set) != -1 && fbneoWorks(set)
                                       : haveMame && m_machines.contains(set) && mameRoms(set) != -1 && mameWorks(set);
        for (const auto &engine : m_recomps) {
            const QString &id = engine->project.id;
            if (recompPlays(id, set)
                && (!emulatorPlays || (!programs().recompPackaged.contains(id) && recompDraws(id, set))))
                return id;
        }
    }
    return emulator;
}

QString ArcadeBackend::emulatorFor(const QString &set, const QString &chosen, bool fbneoUsable, bool haveMame) const {
    // One MAME doesn't know, whatever was chosen: without FinalBurn Neo
    // ready, it says what is missing.
    if (fbneoOnly(set))
        return QStringLiteral("fbneo");
    const bool fbneo = fbneoUsable && fbneoHas(set);
    // MAME chosen is MAME, with none installed too: the game then says so
    // (play()), rather than playing in FinalBurn Neo against the choice.
    // FinalBurn Neo chosen without it falls to MAME, which says what is
    // missing of FinalBurn Neo's.
    if (chosen == QLatin1String("mame"))
        return QStringLiteral("mame");
    if (!fbneo)
        return QStringLiteral("mame");
    if (chosen == QLatin1String("fbneo") || !haveMame)
        return QStringLiteral("fbneo");
    // Auto, where Check ROMs found files missing for one engine and none
    // for the other, or where the game doesn't work in one by its own word
    // and does in the other, which wasn't found to lack files: the other,
    // whatever would have it otherwise.
    const int mameFiles = mameRoms(set);
    const int fbneoFiles = fbneoRoms(set);
    const bool mameWell = mameWorks(set);
    const bool fbneoWell = fbneoWorks(set);
    if ((fbneoFiles == -1 && mameFiles == 1) || (!fbneoWell && mameWell && mameFiles != -1))
        return QStringLiteral("mame");
    if ((mameFiles == -1 && fbneoFiles == 1) || (!mameWell && fbneoWell && fbneoFiles != -1))
        return QStringLiteral("fbneo");
    return fbneoWanted() ? QStringLiteral("fbneo") : QStringLiteral("mame");
}

QList<std::pair<QString, QString>> ArcadeBackend::engineLists() const {
    QList<std::pair<QString, QString>> lists;
    if (tadReady())
        lists.append({ QStringLiteral("tadrecomp"), QStringLiteral("TAD reComp") });
    for (const auto &engine : m_recomps) {
        if (recompOn(engine->project.id))
            lists.append({ engine->project.id, engine->project.name });
    }
    return lists;
}

bool ArcadeBackend::isEngineList(const QString &id) const {
    return (id == QLatin1String("tadrecomp") && tadReady()) || (recompOf(id) && recompOn(id));
}

QStringList ArcadeBackend::madeSets(const QString &filter) const {
    if (const auto made = m_madeSets.constFind(filter); made != m_madeSets.constEnd())
        return *made;
    QStringList sets;
    if (filter == QLatin1String("achievements") && m_achievements && !m_account->key().isEmpty()) {
        // The games where achievements or a leaderboard's scores can be had:
        // with Online High Scores on RetroAchievements, those that play in
        // FinalBurn Neo and that RetroAchievements has a set of, by the hash
        // of their own file (a clone's own, not its parent's), as its list of
        // games says. The list needs the key.
        m_retroAchievements->wantList();
        const bool ready = fbneoReady();
        const bool haveMame = !mamePath().isEmpty();
        for (const QString &set : index().games) {
            if (ready && engineFor(set, ready, haveMame) == QLatin1String("fbneo")
                && m_retroAchievements->hasGame(m_sets.value(set)))
                sets << set;
        }
    } else if (filter == QLatin1String("netplay") && m_onlinePlay) {
        // The games that can be hosted, and joined in the lobby, with Online
        // Play on: FinalBurn Neo's, whichever engine plays them off line, as
        // a game online plays in it, whole as far as Check ROMs found, with
        // the memory to host them (canHost(), netplayRefusal()); and a
        // recomp engine's, hosted in its program (netEngine()).
        for (const QString &set : index().games) {
            if (canHost(set))
                sets << set;
        }
    } else if (filter == QLatin1String("tadrecomp")) {
        // TAD reComp's: the games its core plays, their zips and the mods
        // made of them, whichever engine Auto or the game's choice plays
        // them in.
        for (const QString &set : index().games) {
            if (tadHas(set))
                sets << set;
        }
    } else if (recompOf(filter)) {
        // A recomp engine's: the games it plays, their sets' check passed,
        // whichever engine Auto or the game's choice plays them in, and the
        // TAD reComp mods of its games (TAD reComp Programs'), which play in
        // the core.
        if (recompOn(filter)) {
            const recomp::Catalog &catalog = recompCatalog(filter);
            const bool mods = tadReady();
            for (const QString &set : index().games) {
                if (recompPlays(filter, set) || (mods && tadHas(set) && isTadMod(set) && catalog.gameOf(libretro::tadModOf(set))))
                    sets << set;
            }
        }
    } else if (filter == QLatin1String("vertical")) {
        // The games whose screen stood upright in their cabinets, taller than
        // wide, as MAME or FinalBurn Neo's list has it (gameAspect()): the
        // ones a monitor turned on its side is for (Settings → Screen →
        // Monitor).
        for (const QString &set : index().games) {
            if (gameAspect(set) < 1.0)
                sets << set;
        }
    }
    m_madeSets.insert(filter, sets);
    return sets;
}

bool ArcadeBackend::filterPending(const QString &filter) const {
    if (const RecompEngine *engine = recompOf(filter))
        return menuShows(filter) && recompOn(filter) && (engine->checking || !engine->verdictsLoaded);
    return filter == QLatin1String("achievements") && m_achievements && !m_account->key().isEmpty() && menuShows(filter)
           && m_retroAchievements->listPending();
}

QVariantList ArcadeBackend::engineChoices(const QString &set) const {
    // One MAME doesn't know plays in FinalBurn Neo alone: MAME, chosen for
    // it before, is Auto, and with nothing to choose its options have no
    // Engine (GameChoice's offered(), the engine's with three choices at least).
    const bool only = fbneoOnly(set);
    QString chosen = m_engines.value(set).toString();
    if (only && chosen == QLatin1String("mame"))
        chosen.clear();
    // A recomp engine chosen for a set it no longer plays: Auto's.
    if (recompOf(chosen) && !recompPlays(chosen, set))
        chosen.clear();
    // TAD reComp, chosen while it was here: Auto's, as it no longer is.
    const bool tad = tadHere(set);
    if (chosen == QLatin1String("tadrecomp") && !tad)
        chosen.clear();
    const auto choice = [&chosen](const QString &id, const QString &label) {
        return QVariantMap{ { QStringLiteral("id"), id }, { QStringLiteral("label"), label },
                            { QStringLiteral("current"), chosen == id || (id == QLatin1String("auto") && chosen.isEmpty()) } };
    };
    // A mod of a set of TAD reComp's: TAD reComp alone, nothing to choose.
    if (isTadMod(set))
        return QVariantList{ choice(QStringLiteral("auto"), QStringLiteral("Auto (TAD reComp)")),
                             choice(QStringLiteral("tadrecomp"), QStringLiteral("TAD reComp")) };
    // The recomp engines that play it, in the projects' order: Auto's the
    // first of them; and TAD reComp, here, for one of its sets.
    QVariantList recompChoices;
    if (tad)
        recompChoices << choice(QStringLiteral("tadrecomp"), QStringLiteral("TAD reComp"));
    for (const auto &engine : m_recomps) {
        if (recompPlays(engine->project.id, set))
            recompChoices << choice(engine->project.id, engine->project.name);
    }
    // Auto as it stands: what the game would play in left to it (its list's
    // engine, else engineFor()'s). MAME with none installed says so, as
    // choosing it has the game say so too.
    const bool haveMame = !mamePath().isEmpty();
    const QString listed = listEngine(set, QString());
    const QString autoLabel = QStringLiteral("Auto (%1)").arg(
        engineName(listed.isEmpty() ? engineFor(set, fbneoReady(), haveMame, QString()) : listed));
    if (only)
        return QVariantList{ choice(QStringLiteral("auto"), autoLabel),
                             choice(QStringLiteral("fbneo"), QStringLiteral("FinalBurn Neo")) }
               + recompChoices;
    const bool fbneo = fbneoPlays(set);
    QVariantList choices{ choice(QStringLiteral("auto"), autoLabel),
                          choice(QStringLiteral("mame"),
                                 haveMame ? QStringLiteral("MAME") : QStringLiteral("MAME (Not Installed)")) };
    if (fbneo)
        choices << choice(QStringLiteral("fbneo"), QStringLiteral("FinalBurn Neo"));
    return choices + recompChoices;
}

void ArcadeBackend::setEngine(const QString &set, const QString &engine) {
    if (!m_appCore || !mame::isShortName(set))
        return;
    QVariantMap engines = m_engines;
    if (engine == QLatin1String("mame") || engine == QLatin1String("fbneo") || engine == QLatin1String("tadrecomp")
        || recompOf(engine))
        engines.insert(set, engine);
    else
        engines.remove(set);
    // Comes back through onSettingChanged(), which takes it.
    m_appCore->save_setting(kModuleId, QStringLiteral("engines"), engines);
}

QVariantList ArcadeBackend::difficultyChoices(const QString &set) const {
    const mame::Machine *machine = machineOf(set);
    if (!machine || !machine->difficulty.isValid() || engineOf(set) != QLatin1String("mame"))
        return {};
    const mame::Dip &dip = machine->difficulty;
    // The one chosen, else the board's own; one no longer among them, the
    // board's.
    QString chosen = m_difficulties.value(set).toString();
    if (std::none_of(dip.values.cbegin(), dip.values.cend(), [&](const auto &v) { return v.first == chosen; }))
        chosen = dip.defaultName();
    QVariantList out;
    for (const auto &value : dip.values)
        out << QVariantMap{ { QStringLiteral("id"), value.first }, { QStringLiteral("label"), value.first },
                            { QStringLiteral("current"), value.first == chosen } };
    return out;
}

QVariantList ArcadeBackend::monitorChoices(const QString &set) const {
    if (!screenMonitor().isEmpty() || !m_sets.contains(set) || !(gameAspect(set) < 1.0))
        return {};
    QString chosen = m_monitors.value(set).toString();
    if (!mame::isTurned(chosen))
        chosen = QStringLiteral("default");
    const QString byDefault = m_verticalMonitor.isEmpty() ? QStringLiteral("Horizontal") : m_verticalMonitor;
    QVariantList out;
    for (const QString &id : { QStringLiteral("default"), QString(mame::kTurnedRight), QString(mame::kTurnedLeft) })
        out << QVariantMap{ { QStringLiteral("id"), id },
                            { QStringLiteral("label"), id == QLatin1String("default")
                                                           ? QStringLiteral("Default (%1)").arg(byDefault) : id },
                            { QStringLiteral("current"), id == chosen } };
    return out;
}

QString ArcadeBackend::favoritesFile() const {
    return m_gamesFolder + QStringLiteral("/osdos-favorites.txt");
}

QStringList ArcadeBackend::favoriteSets() const {
    QStringList sets;
    const QVariantList favorites = m_appCore ? m_appCore->get_list(kModuleId, QStringLiteral("favorites")) : QVariantList();
    for (const QVariant &v : favorites) {
        const QString path = v.toMap().value(QStringLiteral("path")).toString();
        if (path.startsWith(QLatin1String("game:")) && !sets.contains(path.mid(5)))
            sets << path.mid(5);
    }
    return sets;
}

int ArcadeBackend::favoritesCount() const {
    return int(favoriteSets().size());
}

QString ArcadeBackend::favoritesText(const QStringList &sets) const {
    QString text = QStringLiteral("# OSD/OS's Arcade favorites: a game's set a line, its title after the #.\n"
                                  "# Settings → Arcade → Favorites → Import adds those that aren't favorites yet.\n");
    for (const QString &set : sets) {
        const mame::Machine *machine = machineOf(set);
        const QString title = machine && !machine->description.isEmpty() ? machine->description : m_sets.value(set);
        text += title.isEmpty() ? set + QLatin1Char('\n')
                                : set.leftJustified(12) + QStringLiteral(" # ") + title + QLatin1Char('\n');
    }
    return text;
}

bool ArcadeBackend::isFavoriteName(const QString &set) {
    // MAME's names, and a TAD reComp mod's as the games folder reads its zip
    // ("<set>-<mod>-<version>", libretro::tadModOf()) in the letters OSD/OS
    // Setup carries (SetupFile's, osdos-setup's and the site's alike): a
    // file's name, never a path.
    static const QRegularExpression kMod(QStringLiteral("^[a-z0-9_]{1,64}-[a-z0-9_.+-]{1,128}$"));
    return mame::isShortName(set) || (!libretro::tadModOf(set).isEmpty() && kMod.match(set).hasMatch());
}

QStringList ArcadeBackend::setsOfFavoritesText(const QString &text) {
    QStringList sets;
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (const QString &line : lines) {
        // A set alone before any #: a line of words is none.
        const QString set = line.section(QLatin1Char('#'), 0, 0).trimmed().toLower();
        if (isFavoriteName(set) && !sets.contains(set))
            sets << set;
    }
    return sets;
}

QVariantMap ArcadeBackend::addFavorites(const QStringList &sets) {
    const QStringList there = favoriteSets();
    QStringList adding;
    int already = 0;
    for (const QString &set : sets) {
        if (there.contains(set))
            ++already;
        else if (!adding.contains(set))
            adding << set;
    }
    const int room = std::max(0, kMostFavorites - int(there.size()));
    const int full = std::max(0, int(adding.size()) - room);
    adding = adding.mid(0, room);
    // Each put first: the file's first one last, so that they keep its order.
    // With its title where MAME has said it; else none, and the title is
    // MAME's once it has (startupGameOptions(); the lists' are anyway).
    // In one write of the lists' file, not one a game.
    QVariantList entries;
    for (auto it = adding.crbegin(); it != adding.crend(); ++it) {
        const mame::Machine *machine = machineOf(*it);
        const QString title = machine ? machine->description : QString();
        entries.append(QVariantMap{ { QStringLiteral("name"), title },
                                    { QStringLiteral("path"), QStringLiteral("game:") + *it },
                                    { QStringLiteral("isFolder"), false } });
    }
    // Not saved (a card that is full, a lists.json that can't be read and
    // so isn't written over): none of them is a favourite, and none is
    // said to be.
    const bool saved = adding.isEmpty()
                       || (m_appCore && m_appCore->add_all_to_list(kModuleId, QStringLiteral("favorites"), entries,
                                                                   kMostFavorites));
    if (!saved)
        adding.clear();
    if (!adding.isEmpty()) {
        m_madeSets.clear();
        emit gamesChanged();
    }
    return { { QStringLiteral("added"), int(adding.size()) }, { QStringLiteral("there"), already },
             { QStringLiteral("full"), full }, { QStringLiteral("saved"), saved } };
}

QVariantMap ArcadeBackend::exportFavorites() {
    const QStringList sets = favoriteSets();
    const QString file = favoritesFile();
    if (sets.isEmpty())
        return { { QStringLiteral("ok"), false }, { QStringLiteral("message"), QStringLiteral("No favorites to export") } };
    if (!QFileInfo(m_gamesFolder).isDir() || !writeFileAtomically(file, favoritesText(sets).toUtf8()))
        return { { QStringLiteral("ok"), false },
                 { QStringLiteral("message"), QStringLiteral("Couldn't write ") + file } };
    return { { QStringLiteral("ok"), true },
             { QStringLiteral("message"), QStringLiteral("%1 favorite%2 written to %3")
                                              .arg(sets.size()).arg(sets.size() == 1 ? "" : "s", file) } };
}

QVariantMap ArcadeBackend::importFavorites() {
    const QString file = favoritesFile();
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly))
        return { { QStringLiteral("ok"), false },
                 { QStringLiteral("message"), QStringLiteral("No file to import: put osdos-favorites.txt in ") + m_gamesFolder } };
    const QStringList sets = setsOfFavoritesText(QString::fromUtf8(in.read(1024 * 1024)));
    if (sets.isEmpty())
        return { { QStringLiteral("ok"), false }, { QStringLiteral("message"), file + QStringLiteral(" names no game") } };
    const QVariantMap done = addFavorites(sets);
    if (!done.value(QStringLiteral("saved")).toBool())
        return { { QStringLiteral("ok"), false },
                 { QStringLiteral("message"), QStringLiteral("The favorites couldn't be saved: none added from ") + file } };
    QStringList parts{ QStringLiteral("%1 added").arg(done.value(QStringLiteral("added")).toInt()) };
    if (done.value(QStringLiteral("there")).toInt() > 0)
        parts << QStringLiteral("%1 there already").arg(done.value(QStringLiteral("there")).toInt());
    if (done.value(QStringLiteral("full")).toInt() > 0)
        parts << QStringLiteral("%1 didn't fit (%2 favorites at most)")
                     .arg(done.value(QStringLiteral("full")).toInt()).arg(kMostFavorites);
    return { { QStringLiteral("ok"), true },
             { QStringLiteral("message"), QStringLiteral("From ") + file + QStringLiteral(": ") + parts.join(QStringLiteral(", ")) } };
}

void ArcadeBackend::afterReadTakeSetupFavorites() {
    if (QFileInfo::exists(setupFavoritesPath()))
        afterRead([this] { takeSetupFavorites(); });
}

void ArcadeBackend::takeSetupFavorites() {
    QFile file(setupFavoritesPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray list = QJsonDocument::fromJson(file.read(1024 * 1024)).object()
                                .value(QStringLiteral("favorites")).toArray();
    file.close();
    QStringList sets;
    for (const QJsonValue &v : list) {
        const QString set = v.toString().toLower();
        if (isFavoriteName(set))
            sets << set;
    }
    const QVariantMap done = addFavorites(sets);
    // Kept where they couldn't be saved, for the next start to take: gone,
    // they would be lost with nothing said.
    if (!done.value(QStringLiteral("saved")).toBool()) {
        qWarning("[Arcade] Favorites from OSD/OS Setup couldn't be saved: kept for the next start");
        return;
    }
    qInfo("[Arcade] Favorites from OSD/OS Setup: %d added, %d there already, %d didn't fit",
          done.value(QStringLiteral("added")).toInt(), done.value(QStringLiteral("there")).toInt(),
          done.value(QStringLiteral("full")).toInt());
    QFile::remove(setupFavoritesPath());
}

void ArcadeBackend::setMonitor(const QString &set, const QString &monitor) {
    if (!m_appCore || !mame::isShortName(set))
        return;
    QVariantMap monitors = m_monitors;
    if (mame::isTurned(monitor))
        monitors.insert(set, monitor);
    else
        monitors.remove(set);
    // Comes back through onSettingChanged(), which takes it.
    m_appCore->save_setting(kModuleId, QStringLiteral("monitors"), monitors);
}

void ArcadeBackend::setDifficulty(const QString &set, const QString &name) {
    if (!m_appCore || !mame::isShortName(set))
        return;
    QVariantMap difficulties = m_difficulties;
    difficulties.insert(set, name);
    // Comes back through onSettingChanged(), which takes it.
    m_appCore->save_setting(kModuleId, QStringLiteral("difficulties"), difficulties);
}

bool ArcadeBackend::fbneoReady() const {
    return !programs().retroarch.isEmpty() && !programs().core.isEmpty() && !m_fbneoMachines.isEmpty();
}

bool ArcadeBackend::tadReady() const {
    return !programs().retroarch.isEmpty() && !programs().tadCore.isEmpty();
}

bool ArcadeBackend::fbneoPlays(const QString &set) const {
    return fbneoReady() && fbneoHas(set);
}

bool ArcadeBackend::fbneoHas(const QString &set) const {
    return m_fbneoMachines.contains(set) && m_sets.contains(set) && !m_folders.contains(set) && !m_misnamed.contains(set);
}

int ArcadeBackend::gamePlayers(const QString &set) const {
    const mame::Machine *machine = machineOf(set);
    return machine && machine->players > 0 ? std::min(machine->players, libretro::kMostPorts) : 0;
}

bool ArcadeBackend::manyButtons(const QString &set) const {
    if (!m_fiveButtonSets) {
        QSet<QString> sets;
        QFile file(m_appRoot + QStringLiteral("/modules/arcade/five-button-sets.txt"));
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
            while (!file.atEnd()) {
                const QString line = QString::fromUtf8(file.readLine()).trimmed();
                if (!line.isEmpty() && !line.startsWith(QLatin1Char('#')))
                    sets.insert(line);
            }
        } else {
            qWarning("[Arcade] %s couldn't be read: every game plays Auto's four-button row",
                     qPrintable(file.fileName()));
        }
        m_fiveButtonSets = sets;
    }
    if (m_fiveButtonSets->contains(set))
        return true;
    const mame::Machine *machine = machineOf(set);
    return machine && !machine->cloneOf.isEmpty() && m_fiveButtonSets->contains(machine->cloneOf);
}

int ArcadeBackend::hostPorts(const QString &set, int *most) const {
    // As many as the game plays at once. A game whose players aren't known
    // (a set MAME doesn't know: FinalBurn Neo's list doesn't say) may play
    // two or six: the host keeps port 1 alone, so that a machine joining has
    // port 2 whichever it is (a second stick of the host's would take it, and
    // in a two-player game the machine joining would then drive no one), and
    // the machines joining may take ports up to six.
    const int players = gamePlayers(set);
    if (most)
        *most = players > 0 ? players : libretro::kMostPorts;
    if (players < 2)
        return 1;
    return std::clamp(libretro::localPorts(controllers::playerGuids()), 1, players - 1);
}

QString ArcadeBackend::onlineLayout(const QString &set, bool hosting, bool lan) const {
    const QString panel = QStringLiteral("panel"), classic = QStringLiteral("classic");
    // On the local network, the panel's for a game of up to four players,
    // hosted or joined (an OSD/OS host gives it, whatever its players have).
    if (lan)
        return libretro::hostLayout({}, {}, gamePlayers(set), true) == libretro::Launch::Layout::Panel ? panel : classic;
    if (!hosting)
        return classic;
    QList<bool> panels;
    const QStringList guids = controllers::playerGuids();
    const QStringList names = controllers::playerNames();
    const QList<controllers::ArcadeBinds> arcade = controllers::playerArcade();
    QList<QStringList> binds;
    for (int p = 0; p < guids.size(); ++p) {
        panels << (!guids.at(p).isEmpty() && controllers::isJammaStick(names.value(p)));
        // A player on Auto counts as having none (it plays as Engine's online).
        binds << (guids.at(p).isEmpty() ? QStringList() : arcade.value(p).retroarchOnline());
    }
    return libretro::hostLayout(panels, binds, gamePlayers(set), false) == libretro::Launch::Layout::Panel ? panel
                                                                                                          : classic;
}

void ArcadeBackend::leaveGame() {
    if (m_playing.isEmpty() || !m_launcher->isRunning())
        return;
    qInfo("[Arcade] A remote's Back held: ending %s", qPrintable(m_playing));
    m_leaving = true;
    m_launcher->requestStop();
}

QString ArcadeBackend::wayBack(const QString &engine) const {
    const RecompEngine *recompEngine = recompOf(engine);
    if (!recompEngine)
        return QStringLiteral("together");
    // Its programs' own: Esc, or Coin and Start held, ends them.
    if (!recompEngine->project.menu)
        return QStringLiteral("quit");
    return PadHold::available() ? QStringLiteral("hold") : QStringLiteral("menu");
}

QString ArcadeBackend::engineName(const QString &engine) const {
    if (engine == QLatin1String("mame"))
        return QStringLiteral("MAME");
    if (engine == QLatin1String("fbneo"))
        return QStringLiteral("FinalBurn Neo");
    if (engine == QLatin1String("tadrecomp"))
        return QStringLiteral("TAD reComp");
    const RecompEngine *recompEngine = recompOf(engine);
    return recompEngine ? recompEngine->project.name : QString();
}

QString ArcadeBackend::recompReady(const QString &name, const RecompEngine &engine) {
    const recomp::Project &project = engine.project;
    const recomp::Game *game = recompCatalog(project.id).gameOf(name);
    // Not over its programs being taken away. While a newer version
    // downloads, the one here plays on (ProgramInstaller::hold()).
    if (engine.removing) {
        m_lastError = QStringLiteral("%1 is being removed").arg(project.name);
        return QString();
    }
    if (!game || !recompInstalled(project.id)) {
        m_lastError = (engine.installer->running() ? QStringLiteral("%1 is still downloading")
                                                   : QStringLiteral("%1 is not installed: Settings → Arcade → %1"))
                          .arg(project.name);
        return QString();
    }
    if (!recompOn(project.id)) {
        m_lastError = QStringLiteral("%1 is off: Settings → Arcade → %1").arg(project.name);
        return QString();
    }
    const QString program = recompProgram(engine, game->id);
    if (!recomp::hasProgram(program)) {
        const QString version = recompSourceVersion(engine);
        // A game of a version newer than the one installed: that one is on
        // its way, or it is what the engine's page downloads.
        m_lastError = programs().recompPackaged.contains(project.id)
                          ? QStringLiteral("OSD/OS's package has no program of %1 for %2").arg(project.name, game->id)
                      : engine.waiting
                          ? QStringLiteral("%1 %2 plays this game: its download is waiting to start")
                                .arg(project.name, project.version)
                      : engine.installer->running()
                          ? QStringLiteral("%1 %2 plays this game: it is still downloading")
                                .arg(project.name, project.version)
                      : !version.isEmpty() && version != project.version
                          ? QStringLiteral("%1 %2 plays this game, %3 is installed: Settings → Arcade → %1 updates it")
                                .arg(project.name, project.version, version)
                          : QStringLiteral("%1 has no program for %2: download it again in Settings → Arcade → %1")
                                .arg(project.name, game->id);
        return QString();
    }
    if (!m_sets.contains(name)) {
        m_lastError = QStringLiteral("The game is no longer in the games folder");
        return QString();
    }
    return program;
}

bool ArcadeBackend::recompBusy(const QString &id) const {
    return (m_launcher->isBusy() && m_playingEngine == id) || (m_pendingCopy && m_pendingCopy->engine == id);
}

bool ArcadeBackend::playRecomp(const QString &name, const RecompEngine &engine, const RecompNet &net) {
    // One game at a time, whether hosted, joined or played alone, as play()
    // checks before coming here.
    if (running()) {
        m_lastError = QStringLiteral("A game is still running");
        return false;
    }
    const QString program = recompReady(name, engine);
    if (program.isEmpty())
        return false;
    const recomp::Project &project = engine.project;
    const recomp::Game &game = *recompCatalog(project.id).gameOf(name);
    // The set's own file: its zip, 7z or folder, the parent's beside it.
    const QString setPath = m_gamesFolder + QLatin1Char('/') + m_sets.value(name);
    // Or its copy, where its programs don't read what it is: as the check
    // said, or, before the check has said, where the set's own file is of a
    // kind they don't read.
    const recomp::Verdict *verdict = recompVerdict(project.id, name);
    const QStringList formats = recompFormats(engine);
    const bool copy = verdict ? verdict->copy
                              : !formats.contains(recomp::formatOf(setPath)) && formats.contains(QLatin1String("folder"));
    if (!copy)
        return startRecomp(name, engine, program, setPath, net);
    const QString copyPath = recomp::copyPath(project, m_dataRoot, name);
    if (recomp::copyIsCurrent(game, setPath, copyPath))
        return startRecomp(name, engine, program, copyPath, net);
    // Made first, off the app's thread, MAME's asking stopped meanwhile as
    // for a game; the loading screen says why it waits.
    qInfo("[Arcade] %s in %s: its copy made first in %s", qPrintable(name), qPrintable(project.name),
          qPrintable(copyPath));
    pauseScan();
    m_romCheck->pause();
    m_pendingCopy = PendingCopy{ name, project.id, net };
    m_preparing = QStringLiteral("Unpacking the set for %1, the first time only").arg(project.name);
    emit runningChanged();
    emit preparingChanged();
    whenDone(QtConcurrent::run([game, name, setPath, copyPath] { return recomp::makeCopy(game, name, setPath, copyPath); }),
             [this, copyPath](const QString &why) {
            m_preparing.clear();
            emit preparingChanged();
            // The loading screen drawn again without its line before the
            // game takes the screen, as a headless Pi hands it over (the
            // module's handOverDelay).
            QTimer::singleShot(150, this, [this, copyPath, why] {
                const PendingCopy pending = *std::exchange(m_pendingCopy, std::nullopt);
                const RecompEngine *engine = recompOf(pending.engine);
                const QString program = why.isEmpty() ? recompReady(pending.game, *engine) : QString();
                if (!why.isEmpty()) {
                    m_lastError = QStringLiteral("%1 could not unpack the set: %2").arg(engine->project.name, why);
                    qWarning("[Arcade] %s", qPrintable(m_lastError));
                }
                // startRecomp() has MAME's asking go on where it fails.
                const bool tried = !program.isEmpty();
                if (tried && startRecomp(pending.game, *engine, program, copyPath, pending.net))
                    return;
                // Not started after all, said so as a game that ended, as a
                // join waiting for its ports is.
                m_launcher->clearOutput();
                emit runningChanged();
                emit finished(1, QStringLiteral("failed_to_start"), m_lastError);
                if (!tried)
                    resumeMame();
            });
        });
    return true;
}

bool ArcadeBackend::startRecomp(const QString &name, const RecompEngine &engine, const QString &program,
                                const QString &setPath, const RecompNet &net) {
    const recomp::Project &project = engine.project;
    const recomp::Game *game = recompCatalog(project.id).gameOf(name);
    // A newer version that is downloading goes into place once the game has
    // ended.
    if (!engine.installer->hold()) {
        m_lastError = QStringLiteral("%1 is being updated: ready in a moment").arg(project.name);
        resumeMame();
        return false;
    }
    auto letGo = qScopeGuard([&engine] { engine.installer->release(); });
    // Nor is its program packed and taken away as it starts: the packing
    // stops, the one under way (a few seconds at most) finished first.
    if (m_packing) {
        m_packing->end();
        m_packed.waitForFinished();
    }
    // Its program unpacked first, where the disk is short and it is kept
    // packed: some 30 MB, a fraction of a second.
    if (const QString why = recomp::readyProgram(program); !why.isEmpty()) {
        m_lastError = QStringLiteral("%1's program could not be unpacked: %2").arg(project.name, why);
        qWarning("[Arcade] %s", qPrintable(m_lastError));
        resumeMame();
        return false;
    }
    const QString rom = QDir::toNativeSeparators(setPath);
    // What it keeps between games in the folder its launcher keeps for the
    // game, made first: the programs make none.
    const QString data = recomp::dataFolder(project, m_dataRoot, *game, m_recompOs == QLatin1String("windows"));
    for (const QString &folder : recomp::dataFolders(project, data)) {
        if (!QDir().mkpath(folder))
            qWarning("[Arcade] %s could not be made: %s keeps nothing of the game", qPrintable(folder),
                     qPrintable(project.name));
    }
    // Each player's Game Buttons, as MAME and FinalBurn Neo are given them,
    // in the game's settings (its row's "pad": [gamepad1] lp = x): Auto's
    // row by the buttons the list says the game has (a fighter's six where
    // it names none); Engine's leaves the program's own layout, and what
    // OSD/OS wrote before is taken back for it (recomp::writePadButtons()).
    // And each player's pad, as MAME's mapdevice lines give it
    // ([controllers] <GUID> = 1).
    const bool many = game->buttons.isEmpty() || game->buttons.size() >= 5;
    QList<QStringList> pads;
    for (const controllers::ArcadeBinds &binds : controllers::playerArcade())
        pads << binds.sdlFor(many);
    QString padError;
    if (!recomp::writePadButtons(project, data, pads, controllers::playerGuids(), &padError))
        qWarning("[Arcade] %s: the players' buttons aren't the game's: %s", qPrintable(project.name),
                 qPrintable(padError));
    if (!project.padSettings.isEmpty())
        qInfo("[Arcade] %s", qPrintable(controllers::playersLogLine(project.name, QStringLiteral("SDL 3"), many, pads)));
    // The picture's shape on the screen, as MAME and RetroArch are given it
    // (Emulator Video → Screen Shape and Game Picture): on a TV's tube, at
    // 720 x 480, its program would draw the cabinet's 4:3 narrower than the
    // glass, black at its sides (recomp::shapeArguments()). Over the
    // network, how it is played after the rest (recompnet::arguments()):
    // the name it goes by there, a code, an address.
    const double screen = screenGlass();
    // A monitor on its side (Settings → Screen → Rotation, Vertical Games):
    // a vertical game's picture as its board sends it, or turned half
    // round, where its programs can (recompTurn()), lying along the
    // screen's lines; else, with the engine chosen for the game, its
    // programs' own, stood up on the screen as it is.
    const std::optional<QStringList> turn = recompTurn(project.id, name);
    if (!turn)
        qWarning("[Arcade] %s can't turn %s for a monitor %s: its picture stands up on the screen as it is",
                 qPrintable(project.name), qPrintable(name), qPrintable(monitorFor(name)));
    const QStringList turned = turn.value_or(QStringList());
    double shown = game->rotate ? (game->rotate % 180 ? 3.0 / 4.0 : 4.0 / 3.0) : gameAspect(name);
    if (!turned.isEmpty())
        shown = 1.0 / shown;
    const RecompPicture picture = recompPicture(*game, name, turn);
    const mame::Machine &figures = picture.figures;
    const bool standing = picture.standing;
    const int pictureLines = standing ? game->width : game->height;
    // On a Linux console with no display server, OSD/OS's own SDL 3 with
    // KMS/DRM (recompsdl::consoleEnvironment(), below); on a Pi's, what its
    // programs can't do there left out (the row's "piConsole").
    const QList<QPair<QString, QString>> console = recompsdl::consoleEnvironment(libretro::packageLibraryFolder());
    const bool pi = m_board == board::Family::Pi4 || m_board == board::Family::Pi5;
    const QStringList start = QStringList{ project.romOption, rom } + recomp::dataArguments(project, data)
                              + QStringList{ QStringLiteral("--fullscreen") }
                              + (pi && !console.isEmpty() ? project.piConsole : QStringList());
    // Told of the arcade monitor where the screen's own mode is one its
    // programs take for one's (JAMMA 240p super's 1920 x 240), as on Game's
    // Own Mode, below, and for a game that may be told of it there: on the
    // mode's columns taken for square its menu would be a sixth as wide as
    // it should, and so would Neogecomp's and Spelunkomp's picture.
    const QStringList crt = recompCrt(project, *game, picture, m_screenSize);
    // (one --features of them all: Spelunkomp's programs read the last alone)
    const QStringList args = recomp::joinFeatures(
        start + recomp::shapeArguments(project, shown, screen, m_screenSize, m_fitScreen)
        + recomp::fitArguments(project, pictureLines, m_screenSize.height()) + crt + turned + net.args);

    ScriptEntry entry;
    entry.path = program;
    entry.basename = game->id;
    entry.meta.name = descriptionOf(name);
    entry.meta.mode = QStringLiteral("takeover");
    // The program is the whole run, as MAME is.
    entry.meta.wait = QStringLiteral("program");
    entry.argv = args;
    // Where its files are (its shaders, librashader beside it).
    entry.workingDirectory = recompProgramsFolder(engine);
    // The pads as the menus know them, as MAME's and RetroArch's SDL are
    // told (SDL 3 reads the same variables), then what a console needs: on
    // a Linux console with no display server, OSD/OS's own SDL 3 with
    // KMS/DRM in the package's library folder, which the program's SDL
    // takes over its own through SDL's dynamic API (SDL3_DYNAMIC_API,
    // SDL_VIDEO_DRIVER=kmsdrm); nothing on a desktop or elsewhere, where
    // its own SDL draws (recompsdl::consoleEnvironment()).
    entry.environment = padEnvironment(m_dataRoot);
    entry.environment << console;
    // Its SDL 3 finding each pad by the GUID its player's is written under
    // in [controllers], as OSD/OS's SDL 2 does: the HIDAPI drivers SDL 2
    // hasn't got turned off (recompsdl::padDriverEnvironment()), unless
    // OSD/OS's SDL 2 is sdl2-compat and sees the pads through them itself.
    if (!controllers::sdl2OnSdl3())
        entry.environment << recompsdl::padDriverEnvironment();
    // Its in-game menu confirming with player 1's Select / OK, and its tabs
    // not on a JAMMA stick's Buttons 5 and 6 (recomp::menuEnvironment()).
    bool jamma = false;
    const QStringList guids = controllers::playerGuids();
    const QStringList names = controllers::playerNames();
    for (int p = 0; p < guids.size(); ++p)
        jamma = jamma || (!guids.at(p).isEmpty() && controllers::isJammaStick(names.value(p)));
    entry.environment << recomp::menuEnvironment(project, m_menuSelect, jamma);
    if (!console.isEmpty()) {
        // There, the mode the screen is on kept, whatever the game's SDL
        // would choose (osdos_keepmode.so, as for Game's Own Mode): its
        // Vulkan surface takes the first of the connector's modes that fits
        // the window, which may be another rate or size than the menus'
        // (59.94 Hz's 720x480 for 60 Hz's), and a screen whose mode changes
        // goes black while it locks on, as the game starts and again as the
        // menus come back.
        if (const QString keep = keepModeLibrary(); !keep.isEmpty())
            entry.environment << qMakePair(QStringLiteral("LD_PRELOAD"), keep);
        // On a Pi, Vulkan's loader opening only the board's own driver.
        if (pi)
            entry.environment << recompsdl::vulkanDriverEnvironment(QStringLiteral("broadcom"));
    }
    // Without a sound card that can play now, the game in silence, as MAME
    // is given -sound none and RetroArch no sound: SDL's dummy driver,
    // rather than its programs' SDL left to open a card that can't play.
    if (!AudioOutput::hasPlaybackCard())
        entry.environment << qMakePair(QStringLiteral("SDL_AUDIO_DRIVER"), QStringLiteral("dummy"));
    entry.nice = GameSystem::emulatorNice();
    // Emulator Video → Game's Own Mode, On: the screen on the board's lines and
    // rate (its program's, as its list of sets says: 224 at 59.637 Hz on a
    // CPS-1 or CPS-2), with what keeps the mode found, as for MAME. Its
    // program draws full screen on the mode the screen is on, told it is an
    // arcade monitor's (the row's "crt"): the board's lines one for one and
    // its menu on the board's own pixels, where on the mode's 1920 columns
    // it would be a sixth as wide as it should. A vertical game stood up on
    // the screen gets a mode whose pixels are square (mame::squareColumns():
    // 320 across for 240 lines on a 4:3 glass), as its programs draw it
    // letterboxed on square pixels, and isn't told of the arcade monitor,
    // where its programs show the board's picture as it is, on its side;
    // nor is a game whose turn none of the lists knows (CPS-2 Recomp's
    // list has none: Dimahoo's is MAME's), which may be such a game.
    const auto [upright, across] = recompOwnFigures(picture, screen);
    // (the picture's shape in the mode's pixels: a board's lines across a
    // screen's columns)
    const auto onMode = [&](const QSize &mode, const QStringList &told) {
        entry.modeArgv = recomp::joinFeatures(start + recomp::shapeArguments(project, shown, screen, mode, m_fitScreen)
                                              + recomp::fitArguments(project, pictureLines, mode.height()) + told
                                              + turned + net.args);
        entry.modeEnvironment = { { QStringLiteral("LD_PRELOAD"), keepModeLibrary() } };
    };
    // (none for a picture its programs don't turn for the monitor)
    if (const std::optional<modetest::ModeLine> mode = turn && m_ownMode == OwnModes::On
                                                           ? ownMode(name, project.name, upright, across)
                                                           : std::nullopt) {
        entry.mode = mode;
        onMode(QSize(mode->hdisplay, mode->vdisplay), picture.across ? project.crt : QStringList());
    } else if (const ScreenColumns columns = recompColumns(project, *game, picture); columns.across > 0) {
        // On Auto, the display output's own mode with its pixels as wide as
        // the programs take them to be: the signal the monitor holds for the
        // menus, never another refresh rate, which it may not hold.
        const QSize mode(columns.across, m_screenSize.height());
        qInfo("[Arcade] %s in %s: the screen's own mode asked for with %d pixels across, not %d", qPrintable(name),
              qPrintable(project.name), columns.across, m_screenSize.width());
        entry.modeColumns = columns.across;
        onMode(mode, columns.crt);
    }
    qInfo("[Arcade] %s in %s: %s %s", qPrintable(name), qPrintable(project.name),
          qPrintable(QFileInfo(program).fileName()), qPrintable(args.join(QLatin1Char(' '))));

    // MAME's -listxml stopped meanwhile, as for any game.
    pauseScan();
    m_romCheck->pause();
    QString error;
    m_recompLeaving = false;
    m_leaving = false;
    if (!m_launcher->start(entry, &error)) {
        m_lastError = error;
        resumeMame();
        return false;
    }
    letGo.dismiss();
    m_playing = name;
    m_playingEngine = project.id;
    m_playingNetplay = libretro::Launch::Netplay::None;
    m_playingRecompNet = net.way;
    m_playClock.start();
    // (over the network: the Pi's Wi-Fi watched during it, as for RetroArch)
    m_gameSystem->started(net.way.has_value());
    // Hosted on the local network: said there while it runs, for LAN Games
    // on the other machines, as its program says nothing of it. The game is
    // hosted all the same where it can't be (LanRooms::startAnnouncing()).
    if (net.announce) {
        m_lan->startAnnouncing(*net.announce);
        serveLanGame(name, libretro::Core::FbNeo, project.id);
    }
    // Coin and Start held: the way back (Linux), over the network too.
    m_padHold->start(controllers::padMappings());
    if (!m_played) {
        m_played = true;
        emit playedChanged();
    }
    return true;
}

QString ArcadeBackend::otherEngines(const QString &engine) const {
    if (m_playingNetplay != libretro::Launch::Netplay::None || m_playingRecompNet)
        return QString();
    QStringList names;
    for (const QVariant &choice : engineChoices(m_playing)) {
        const QString id = choice.toMap().value(QStringLiteral("id")).toString();
        const bool plays = id == QLatin1String("mame")
                               ? !mamePath().isEmpty() && !mameLacks(m_playing) && mameWorks(m_playing) && mameRoms(m_playing) != -1
                           : id == QLatin1String("fbneo") ? fbneoPlays(m_playing) && fbneoWorks(m_playing) && fbneoRoms(m_playing) != -1
                                                          : id != QLatin1String("auto");
        if (plays && id != engine)
            names << engineName(id);
    }
    return names.isEmpty() ? QString()
                           : QStringLiteral("\nChoose %1 for the game in its options").arg(names.join(QStringLiteral(" or ")));
}

QString ArcadeBackend::recompNotice(const RecompEngine &engine, int exitCode, const QString &reason) const {
    const QString &name = engine.project.name;
    if (reason == QLatin1String("ok"))
        return QString();
    if (reason == QLatin1String("stopped"))
        return QStringLiteral("The game was stopped");
    // What to do next: another engine that plays it, else its programs
    // downloaded again.
    const QString other = otherEngines(engine.project.id);
    const QString next = !other.isEmpty() ? other
                         : recompDownloadable(engine) && !programs().recompPackaged.contains(engine.project.id)
                             ? QStringLiteral("\nDownload it again in Settings → Arcade → %1").arg(name)
                             : QString();
    if (reason == QLatin1String("failed_to_start"))
        return QStringLiteral("%1's program did not start").arg(name) + next;
    if (m_launcher->lastRunCrashed())
        return QStringLiteral("%1 closed unexpectedly (signal %2)").arg(name).arg(exitCode) + next;
    const recomp::Game *game = recompCatalog(engine.project.id).gameOf(m_playing);
    const QString line = recomp::lastError(m_launcher->outputText(), game ? game->name : QString());
    if (line.isEmpty())
        return QStringLiteral("%1 closed with error %2").arg(name).arg(exitCode) + next;
    return QStringLiteral("%1 stopped: %2").arg(name, line) + other;
}

bool ArcadeBackend::playRetroArch(const QString &name, libretro::Launch::Netplay netplay, const QString &joinAddress,
                                  int portsFrom, int portsGiven, libretro::Launch::Layout layout, libretro::Core coreKind,
                                  int credits, const QString &password) {
    using Netplay = libretro::Launch::Netplay;
    using Core = libretro::Core;
    const bool tad = coreKind == Core::Tad;
    const QString engineName = tad ? QStringLiteral("TAD reComp") : QStringLiteral("FinalBurn Neo");
    // As play() checks before coming here: one game at a time, whether
    // hosted, joined or played alone.
    if (running()) {
        m_lastError = QStringLiteral("A game is still running");
        return false;
    }
    // Not beside RetroArch's download, which sets aside and removes the
    // folder this RetroArch may run from, nor the core's, which replaces
    // the core and its list, as MAME's games aren't beside MAME's (play()).
    if (m_retroarchInstaller->running()) {
        m_lastError = QStringLiteral("RetroArch is still downloading");
        return false;
    }
    if (m_installer->running() && !tad) {
        m_lastError = QStringLiteral("FinalBurn Neo is still downloading");
        return false;
    }
    const QString passwordProblem = libretro::passwordProblem(password);
    if (!passwordProblem.isEmpty()) {
        m_lastError = passwordProblem;
        return false;
    }
    const QString program = retroarchPath();
    if (program.isEmpty()) {
        m_lastError = QStringLiteral("RetroArch is not installed");
        return false;
    }
    // A game hosted on the local network, or a room hosted so: on OSD/OS's
    // LAN core where there is one, which seats the players in the order they
    // come in, and with a CV1000 game keeps the board's 128 MiB of video
    // memory out of each of the states netplay keeps a ring of, more than a
    // Raspberry Pi has room for with libretro's.
    // TAD reComp's core plays its games on any network as off line.
    const bool lanCore = !tad && (netplay == Netplay::LanHost ? playsOnLanCore(name)
                                                              : netplay == Netplay::LanJoin && coreKind == Core::Lan);
    const Core kind = tad ? Core::Tad : lanCore ? Core::Lan : Core::FbNeo;
    const QString core = tad ? libretro::tadCorePath(m_dataRoot)
                         : lanCore ? libretro::lanCorePath(m_dataRoot) : libretro::corePath(m_dataRoot);
    if (core.isEmpty()) {
        m_lastError = noCoreReason(kind);
        return false;
    }
    if (tad ? !libretro::tadPlays(name) && libretro::tadModOf(name).isEmpty() : !m_fbneoMachines.contains(name)) {
        m_lastError = tad ? QStringLiteral("TAD reComp has no game called %1").arg(name) : noFbneoGameReason(name);
        return false;
    }
    // FinalBurn Neo opens a zip or a 7z, TAD reComp a zip, never a folder of
    // files.
    const QString file = m_sets.value(name);
    if (file.isEmpty() || m_folders.contains(name)) {
        m_lastError = !m_folders.contains(name) ? QStringLiteral("The game is no longer in the games folder")
                      : tad                     ? tadZipReason()
                                                : fbneoFolderReason();
        return false;
    }
    if (m_misnamed.contains(name)) {
        m_lastError = looksForLowerCase(engineName, name) + QStringLiteral(": rename the file to ") + mameFileName(name);
        return false;
    }
    if (tad && !tadHas(name)) {
        m_lastError = tadZipReason();
        return false;
    }
    // Over the network, as Playable Online, the rooms and the game's options
    // have it (netplayRefusal()): its files whole as far as Check ROMs
    // found, and the memory RetroArch's states of it need.
    if (netplay != Netplay::None) {
        m_lastError = netplayRefusal(name, kind, libretro::hosts(netplay));
        if (!m_lastError.isEmpty())
            return false;
    }

    // RetroArch's keeping, in a folder of its own: a config with a token in
    // it is no one else's to read.
    const QString home = retroarchHome();
    for (const char *dir : { "system/fbneo", "saves", "states", "config" })
        QDir().mkpath(home + QLatin1Char('/') + QLatin1String(dir));
    QFile::setPermissions(home, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    // The BIOS sets: FinalBurn Neo looks beside the game, then in
    // system/fbneo, where the games folder's bios folder's are linked anew.
    const QString fbneo = home + QStringLiteral("/system/fbneo");
    QDirIterator links(fbneo, QDir::Files | QDir::System);
    while (links.hasNext()) {
        links.next();
        if (links.fileInfo().isSymLink())
            QFile::remove(links.filePath());
    }
    const QString bios = otherFolder(QStringLiteral("bios"));
#ifdef Q_OS_WIN
    // The copies made in place of links (below), by name, as the last game
    // left them: one of a set the bios folder no longer has goes, as a link
    // does elsewhere; a file put there by anything else stays. Windows' names
    // are the same in any case.
    const QString copiesList = fbneo + QStringLiteral("/osdos-bios-copies.txt");
    QSet<QString> stale;
    for (const QByteArray &line : filetext::readText(copiesList, 64 * 1024).split('\n')) {
        const QString name = QString::fromUtf8(line.trimmed()).toLower();
        // A set's file name and nothing else: never a path out of the folder.
        if (!name.isEmpty() && !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\'))
            && name != QLatin1String(".") && name != QLatin1String(".."))
            stale.insert(name);
    }
    QStringList copies;
#endif
    if (!bios.isEmpty()) {
        QDirIterator sets(bios, { QStringLiteral("*.zip"), QStringLiteral("*.7z") }, QDir::Files);
        while (sets.hasNext()) {
            sets.next();
            const QString target = fbneo + QLatin1Char('/') + sets.fileName();
#ifdef Q_OS_WIN
            // Windows makes no symbolic link without a privilege (QFile::link
            // makes a shortcut there, which FinalBurn Neo can't open): a copy
            // of the set, made anew once the set has changed.
            const QFileInfo have(target);
            const QFileInfo set = sets.fileInfo();
            if (!have.exists() || have.size() != set.size() || have.lastModified() < set.lastModified()) {
                QFile::remove(target);
                QFile::copy(set.filePath(), target);
            }
            stale.remove(sets.fileName().toLower());
            if (QFileInfo::exists(target))
                copies << sets.fileName();
#else
            QFile::link(sets.filePath(), target);
#endif
        }
    }
#ifdef Q_OS_WIN
    for (const QString &name : std::as_const(stale))
        QFile::remove(fbneo + QLatin1Char('/') + name);
    if (copies.isEmpty())
        QFile::remove(copiesList);
    else
        writeFileAtomically(copiesList, copies.join(QLatin1Char('\n')).toUtf8() + '\n');
#endif

    libretro::Launch launch;
    // Flathub's RetroArch loads the core from the data folder where its
    // sandbox doesn't see the core's own (an AppImage's, under /tmp): a
    // folder of its own, not cores, where Settings puts libretro's newest.
    launch.core = flatpak::sharedPath(program, core, home + QStringLiteral("/flatpak"));
    launch.coreKind = kind;
    launch.content = m_gamesFolder + QLatin1Char('/') + file;
    launch.config = home + QStringLiteral("/retroarch.cfg");
    launch.log = home + QStringLiteral("/last.log");
    launch.systemDir = home + QStringLiteral("/system");
    launch.saveDir = home + QStringLiteral("/saves");
    launch.stateDir = home + QStringLiteral("/states");
    launch.configDir = home + QStringLiteral("/config");
    launch.remapDir = home + QStringLiteral("/remaps");
    launch.infoDir = home + QStringLiteral("/info");
    // A desktop's RetroArch draws in its window; the console's needs KMS.
    launch.console = onConsole();
    launch.sound = AudioOutput::hasPlaybackCard();
    launch.soundDevice = AudioOutput::alsaDevice();
    // Emulator Video: the picture over the whole screen (Fit to Screen), or
    // in its shape on the screen, its lines whole.
    launch.fill = m_fitScreen;
    // A monitor on its side (Settings → Screen → Rotation, or for a vertical
    // game Emulator Video → Vertical Games): the picture a quarter turn
    // against it, its shape on the screen the other way round.
    const QString turn = monitorFor(name);
    launch.rotation = turn == mame::kTurnedRight ? 1 : turn == mame::kTurnedLeft ? 3 : 0;
    const double shown = launch.rotation % 2 ? 1.0 / gameAspect(name) : gameAspect(name);
    const QString shape = screenShape();
    if (!shape.isEmpty())
        launch.aspect = libretro::viewportAspect(shown, m_screenSize,
                                                 shape == QLatin1String("16:9") ? 16.0 / 9.0 : 4.0 / 3.0);
    else if (launch.rotation % 2)
        launch.aspect = shown;
    launch.integerScale = integerScale();
    // Emulator Video → Frame Buffers and Sound Buffer, by the machine.
    launch.swapchainImages = libretro::swapchainImages(m_board, launch.console, m_frameBuffers);
    const libretro::SoundTuning sound = libretro::soundTuning(m_board, m_soundBuffer);
    launch.audioLatency = sound.latency;
    launch.resamplerQuality = sound.resamplerQuality;
    launch.pingShown = m_showPing;
    launch.stats = m_stats;
    launch.screenSize = m_screenSize;
    if (const std::optional<libretro::GameMode> mode = gameMode()) {
        launch.modeSize = mode->size;
        launch.modeRefresh = mode->refresh;
    }
    // The credits bought, played alone: put in once the game runs
    // (feedCoins()), through a UDP port free on this machine.
    // On a RetroArch whose port the network would reach, Windows presses the
    // coin key instead; elsewhere they are the player's to put in.
    const int coins = netplay == Netplay::None ? std::min(credits, kMaxCredits) : 0;
    const bool coinKey = coins > 0 && !libretro::privateGamepad(program) && coinkey::kAvailable;
    if (coins > 0 && libretro::privateGamepad(program)) {
        QUdpSocket probe;
        if (probe.bind(QHostAddress::AnyIPv4, 0))
            launch.coinPort = probe.localPort();
        else
            qWarning("[Arcade] No port for the credits: the game starts without them");
    }
    const QStringList guids = controllers::playerGuids();
    const QStringList names = controllers::playerNames();
    const QList<controllers::ArcadeBinds> arcade = controllers::playerArcade();
    const bool many = manyButtons(name);
    launch.padsByVendor = libretro::kPadsByVendor;
    // The joypad driver the binds are written for: SDL2's, or on the Mac's
    // official RetroArch, made without SDL2, mfi's.
    launch.joypads = joypadDrivers(program);
    for (int p = 0; p < guids.size(); ++p) {
        launch.pads << (guids.at(p).isEmpty() ? QString()
                                              : libretro::reservedDevice(guids.at(p), names.value(p), launch.padsByVendor));
        launch.panels << (!guids.at(p).isEmpty() && controllers::isJammaStick(names.value(p)));
        // Off line, Auto's row for the game; online, a player on Auto counts
        // as having none, as on Engine's, as a host chooses its layout
        // (hostLayout()), and plays Auto's row on the panel's (below).
        const controllers::ArcadeBinds binds = arcade.value(p);
        launch.arcade << (guids.at(p).isEmpty() ? QStringList()
                          : netplay == Netplay::None ? binds.retroarchFor(many)
                                                     : binds.retroarchOnline());
    }
    // With Online High Scores on, the RetroAchievements account, for
    // FinalBurn Neo's games: TAD reComp's core shows RetroAchievements none
    // of a game's memory.
    m_account->lendTo(launch, m_achievements && !tad);
    launch.netplay = netplay;
    launch.joinAddress = joinAddress;
    // Over the network alone.
    if (netplay != Netplay::None)
        launch.password = password;
    launch.nickname = nickname(netplay == libretro::Launch::Netplay::LanHost
                               || netplay == libretro::Launch::Netplay::LanJoin);
    launch.relay = relay();
    launch.lanSync = m_lanFollow ? libretro::Launch::LanSync::Follow : libretro::Launch::LanSync::Predict;
    const bool hosting = libretro::hosts(netplay);
    // A file of the user's own that sets the controllers over OSD/OS's, saved
    // from RetroArch's menu: the remap file RetroArch loads for the game (its
    // own, its folder's or the core's) where it isn't OSD/OS's, and any
    // config override (the core's, the folder's, the game's) with an input
    // setting in it. It stays as it is and is loaded, and the players' binds
    // are ones that don't need FinalBurn Neo's 6-Button Panel, which OSD/OS's
    // remap file would give them (libretro::Launch::userInput).
    const QString userRemap = libretro::userRemap(launch.remapDir, kind, launch.content);
    QStringList userOverrides;
    for (const QString &path : libretro::overridePaths(launch.configDir, kind, launch.content)) {
        QFile file(path);
        if (file.open(QIODevice::ReadOnly) && libretro::overridesInput(QString::fromUtf8(file.readAll())))
            userOverrides << path;
    }
    launch.userInput = !userRemap.isEmpty() || !userOverrides.isEmpty();
    // Which file wins, in the log: joining, the host's types are the game's
    // all the same, and TAD reComp's core has no panel to leave.
    const QLatin1String withoutPanel(tad || (netplay != Netplay::None && !hosting)
                                         ? ""
                                         : ": the players play on binds without FinalBurn Neo's 6-Button Panel");
    if (!userRemap.isEmpty())
        qInfo("[Arcade] %s is the user's own remap file, which RetroArch loads for the game%s",
              qPrintable(userRemap), withoutPanel.data());
    if (!userOverrides.isEmpty())
        qInfo("[Arcade] the user's own config overrides set the controllers over OSD/OS's settings, the last "
              "over the others (%s)%s",
              qPrintable(userOverrides.join(QStringLiteral(", "))), withoutPanel.data());
    // The controller types every port plays with online: a host's own
    // choice, by its players (the panel's, with a stick or Arcade Buttons
    // among them) and the game's (Classic for five or six players, where one
    // machine may bring more than the panel's three ports), told to the
    // machines joining on the local network with their ports; a machine
    // joining takes what it was told, Classic from a host that said nothing
    // (RetroArch alone, an older OSD/OS, or a room of the lobby).
    // TAD reComp's core has the RetroPad alone: Classic. So it is under a
    // file of the user's own, which leaves no port on the panel.
    launch.layout = !hosting                     ? layout
                    : tad || launch.userInput    ? libretro::Launch::Layout::Classic
                                                 : libretro::hostLayout(launch.panels, launch.arcade, gamePlayers(name),
                                                                        netplay == Netplay::LanHost);
    // On the panel's layout every port is FinalBurn Neo's 6-Button Panel, as
    // a port with Arcade Buttons is off line: a player on Auto plays Auto's
    // row for the game there, as off line, on every machine (a host's own
    // choice of layout counted them as having none).
    launch.manyButtons = many;
    if (netplay != Netplay::None && launch.layout == libretro::Launch::Layout::Panel && !tad) {
        for (int p = 0; p < guids.size(); ++p) {
            if (!guids.at(p).isEmpty())
                launch.arcade[p] = arcade.value(p).retroarchFor(many);
        }
    }
    // The game's ports this machine's players take, as playRetroArch() is
    // declared to give them. On OSD/OS's LAN core the host's player 1 is
    // player 1 and the others take their places in the order they come in, a
    // controller no one plays holding none. On FinalBurn Neo's own core (a
    // build without OSD/OS's) a port is its player, and a machine can't take
    // another once it plays (RetroArch's host drops one that asks). On TAD
    // reComp's a port is its player too, and each machine takes a run of them,
    // one for each of its controllers, as many as are left: the host the
    // ports it would take online (hostPorts()), leaving the others some.
    int most = libretro::kMostPorts;
    const int own = hostPorts(name, &most);
    const int ports = kind != Core::FbNeo ? libretro::localPorts(guids) : 1;
    if (lanCore)
        most = libretro::kMostPorts;
    if (hosting) {
        launch.portsFrom = 1;
        launch.ports = netplay == Netplay::LanHost && !tad ? ports : own;
    } else if (netplay == Netplay::LanJoin && portsFrom > 0) {
        launch.portsFrom = portsFrom;
        launch.ports = std::clamp(portsGiven, 1, ports);
    }
    // No more than RetroArch sends one machine's input for on the layout
    // (libretro::kPanelPorts on the panel's): one more, and the host would
    // drop this machine.
    launch.ports = std::min(launch.ports, libretro::mostPortsOn(launch.layout));
    // Hosting on the local network: the machines joining given their ports
    // from now on.
    if (netplay == Netplay::LanHost)
        m_lan->startClaims(launch.ports, most, kind != Core::FbNeo ? libretro::mostPortsOn(launch.layout) : 1,
                           launch.layout);
    // FinalBurn Neo's remap file: the arcade panels' players, and those with
    // Arcade Buttons, on its 6-Button Panel; none without one, nor online,
    // nor under a file of the user's own (above). One of the user's own
    // stays as it is, loaded in its place unless a game's or a folder's is
    // there (which the log says above).
    const QString remap = libretro::coreRemapPath(launch.remapDir, kind);
    const QString remapText = libretro::remapText(launch);
    QString remapBefore;
    bool written = true;
    if (!libretro::ownsRemap(remap, &remapBefore)) {
        if (remap != userRemap)
            qInfo("[Arcade] %s is the user's own: left as it is", qPrintable(remap));
    } else if (remapText.isEmpty())
        QFile::remove(remap);
    else if (remapText != remapBefore)
        // Whole, not in place as the other files: one cut short (the power
        // gone mid-write) would pass for the user's own (ownsRemap()) and
        // never be written again. Only when it changes, as the core's
        // options below: written whole it is flushed to the card, tens to
        // hundreds of milliseconds there, at every game's start.
        written = QDir().mkpath(QFileInfo(remap).path()) && writeFileAtomically(remap, remapText.toUtf8(), kOwnerOnly);
    // The core's info file, without which RetroArch neither hosts nor joins
    // a game.
    written = written && QDir().mkpath(launch.infoDir)
              && writeFileAnew(libretro::coreInfoPath(launch.infoDir, kind), libretro::coreInfoText(kind).toUtf8(),
                               kOwnerOnly);
    // Over the network, the core's options both machines play with alike, in
    // OSD/OS's own file, which RetroArch reads in place of the user's
    // (libretro::netplayOptionsText()): of theirs, only the picture's, and
    // their file left as it is.
    if (written && netplay != Netplay::None) {
        QFile file(libretro::coreOptionsPath(launch.configDir));
        const QString userOptions = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
        file.close();
        written = QDir().mkpath(launch.configDir)
                  && writeFileAnew(libretro::netplayOptionsPath(launch.configDir),
                                   libretro::netplayOptionsText(userOptions, kind).toUtf8(), kOwnerOnly);
    } else if (written && !launch.achievementsUser.isEmpty()) {
        // RetroAchievements' hardcore mode, the one whose scores the
        // leaderboards take, runs only while no core option it disallows is
        // set, and FinalBurn Neo's default allows patched sets, over which
        // RetroArch would pause it ("Setting not allowed:
        // fbneo-allow-patched-romsets=enabled"). The core's options are given
        // the value hardcore wants, the rest kept, and written only when that
        // changes them: the core's, and the game's own and its folder's,
        // which RetroArch reads over it, where the user saved some from its
        // menu. (Over the network the options it reads have it.)
        const QString core = libretro::coreOptionsPath(launch.configDir);
        for (const QString &options : QStringList{core} + libretro::ownOptionsPaths(launch.configDir, launch.content)) {
            QFile file(options);
            if (options != core && !file.exists())
                continue;
            const QString before = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
            // Closed before it is replaced: Windows renames no file over one
            // still open (QSaveFile's commit), and the game would not start.
            file.close();
            const QString after = libretro::withHardcoreOptions(before);
            if (after != before)
                written = written && QDir().mkpath(QFileInfo(options).path())
                          && writeFileAtomically(options, after.toUtf8(), kOwnerOnly);
        }
    }
    if (!written || !writeFileAnew(launch.config, libretro::configText(launch).toUtf8(), kOwnerOnly)) {
        m_lastError = QStringLiteral("RetroArch's settings could not be written");
        // Nor a part of them left with a password in it.
        if (m_account->takeBack() || !launch.password.isEmpty())
            QFile::remove(launch.config);
        m_lan->stopClaims();
        return false;
    }
    // What each player plays with, the joypad driver as configText() writes
    // it (with the binds in its numbers, and no pad kept for a player on
    // mfi), and a word where it isn't SDL2's.
    const libretro::Joypad joypad = libretro::joypadFor(launch.joypads);
    const QString joypadName = libretro::joypadName(joypad, launch.joypads);
    QList<QStringList> applied = launch.arcade;
    if (joypad == libretro::Joypad::Mfi) {
        for (QStringList &binds : applied) {
            for (QString &bind : binds)
                bind = libretro::mfiBind(bind);
        }
    }
    qInfo("[Arcade] %s",
          qPrintable(controllers::playersLogLine(engineName,
                                                 joypadName.isEmpty() ? QStringLiteral("RetroArch's own") : joypadName,
                                                 many, applied,
                                                 joypad == libretro::Joypad::Mfi ? QStringList() : launch.pads)));
    if (joypad == libretro::Joypad::Mfi)
        qInfo("[Arcade] %s has no SDL2: it reads the pads through Apple's Game Controller framework (mfi), the "
              "binds are written in its numbers, and the players have the pads in the order macOS gives them, "
              "four at most",
              qPrintable(program));
    else if (joypad == libretro::Joypad::Other)
        qWarning("[Arcade] %s has no SDL2 joypad driver: it reads the pads with %s, by numbers of its own, and "
                 "the binds OSD/OS writes, which are SDL's, may not be where the menus have them",
                 qPrintable(program), joypadName.isEmpty() ? "a joypad driver of its own" : "udev's joypad driver");
    // This run's log: the last one's mustn't speak for it.
    QFile::remove(launch.log);

    ScriptEntry entry;
    entry.path = program;
    entry.basename = QStringLiteral("retroarch");
    entry.meta.name = descriptionOf(name);
    entry.meta.mode = QStringLiteral("takeover");
    entry.meta.wait = QStringLiteral("program");    // as MAME's
    entry.argv = libretro::arguments(launch);
    entry.workingDirectory = home;
    entry.environment = padEnvironment(m_dataRoot);
    entry.nice = GameSystem::emulatorNice();
    // Emulator Video → Game's Own Mode, as for MAME: where the game's mode
    // is set, RetroArch is started with a config of that mode's laid over
    // the one above (the screen's refresh rate the mode's, the picture's
    // shape in the mode's pixels, no mode asked for of its own) and
    // preloaded with what makes its KMS context keep the mode it finds;
    // where it isn't, with the arguments above, as without the setting.
    if (const std::optional<modetest::ModeLine> mode = m_ownMode == OwnModes::On ? ownMode(name, engineName)
                                                                                 : std::nullopt) {
        const double tube = shape == QLatin1String("16:9") ? 16.0 / 9.0 : 4.0 / 3.0;
        const QString ownConfig = home + QStringLiteral("/own-mode.cfg");
        const QString text = libretro::ownModeConfigText(
            libretro::kernelRefresh(*mode),
            libretro::viewportAspect(gameAspect(name), QSize(mode->hdisplay, mode->vdisplay), tube), m_fitScreen);
        if (writeFileAnew(ownConfig, text.toUtf8(), kOwnerOnly)) {
            libretro::Launch own = launch;
            own.ownModeConfig = ownConfig;
            entry.mode = mode;
            entry.modeArgv = libretro::arguments(own);
            entry.modeEnvironment = { { QStringLiteral("LD_PRELOAD"), keepModeLibrary() } };
        } else {
            qWarning("[Arcade] %s could not be written: the game plays on the mode the screen is on", qPrintable(ownConfig));
        }
    }

    // As for MAME: the batch MAME is asked meanwhile shares the machine.
    pauseScan();
    m_romCheck->pause();
    QString error;
    if (!m_launcher->start(entry, &error)) {
        m_lastError = error;
        // Not left with the password RetroArch would have had, nor the
        // game's.
        if (m_account->takeBack() || !launch.password.isEmpty())
            QFile::remove(launch.config);
        m_lan->stopClaims();
        resumeMame();
        return false;
    }
    m_playing = name;
    m_playingEngine = tad ? QStringLiteral("tadrecomp") : QStringLiteral("fbneo");
    m_playingCore = kind;
    m_playingNetplay = netplay;
    m_playingLanSync = launch.lanSync;
    m_playingRelay = launch.relay;
    m_playingPassword = !launch.password.isEmpty();
    // Its files for the machines of the local network that haven't them.
    if (netplay == libretro::Launch::Netplay::LanHost)
        serveLanGame(name, kind, QString());
    m_playClock.start();
    m_gameSystem->started(netplay != libretro::Launch::Netplay::None);
    m_padHold->start(controllers::padMappings(), true);
    stopCoins();
    if (launch.coinPort != 0 || coinKey) {
        m_coins = coins;
        m_coinPort = launch.coinPort;
        m_coinLogRead = 0;
        m_coinLogTail.clear();
        m_coinsFrom = -1;
        m_coinClock.start();
        m_coinFeed->setInterval(kCoinLogMs);
        m_coinFeed->start();
    }
    // Over the network: RetroArch's log watched for the failure it would
    // play on alone after.
    if (netplay != libretro::Launch::Netplay::None) {
        m_netplayLogRead = 0;
        m_netplayLogTail.clear();
        m_netplayLog = libretro::NetplayLog(hosting);
        m_netplayWatch->start();
    }
    if (!m_played) {
        m_played = true;
        emit playedChanged();
    }
    return true;
}

bool ArcadeBackend::playsOnLanCore(const QString &set) const {
    return isCv1000(set) || !libretro::lanCorePath(m_dataRoot).isEmpty();
}

bool ArcadeBackend::isCv1000(const QString &set) const {
    return m_fbneoMachines.value(set).sourceFile == QLatin1String("cave/cv1k.cpp");
}

void ArcadeBackend::setMemory(qint64 bytes) {
    if (bytes == m_memory)
        return;
    m_memory = bytes;
    emit gamesChanged();
}

QString ArcadeBackend::netplayTooBig(const QString &set, bool lanCore, bool hosting) const {
    if (m_memory <= 0)
        return QString();
    const auto machine = m_fbneoMachines.constFind(set);
    const qint64 needs = machine == m_fbneoMachines.constEnd()
                             ? 0
                             : libretro::netplayMemory(libretro::netplayStateSize(machine->sourceFile, lanCore), hosting);
    if (needs <= m_memory)
        return QString();
    // As Settings → System → About says a machine's memory.
    const auto gigabytes = [](qint64 bytes) {
        return QStringLiteral("%1 GB").arg(double(bytes) / double(qint64(1) << 30), 0, 'f', 1);
    };
    return QStringLiteral("%1 it over the network needs %2 of memory, and this machine has %3")
        .arg(hosting ? QStringLiteral("Hosting") : QStringLiteral("Joining"), gigabytes(needs), gigabytes(m_memory));
}

QString ArcadeBackend::netplayRefusal(const QString &set, libretro::Core core, bool hosting) const {
    if (core == libretro::Core::Tad) {
        // TAD reComp here: RetroArch and its core; a game of the folder it
        // plays, a zip. Its states are the boards' own, a few hundred KiB.
        if (!tadReady())
            return noCoreReason(core);
        if (!m_sets.contains(set))
            return QStringLiteral("%1 isn't in your games folder").arg(set);
        if (!libretro::tadPlays(set) && libretro::tadModOf(set).isEmpty())
            return QStringLiteral("TAD reComp has no game called %1").arg(set);
        return tadHas(set) ? QString() : tadZipReason();
    }
    const bool lanCore = core == libretro::Core::Lan;
    // FinalBurn Neo here: RetroArch, the core and its list.
    if (!fbneoReady())
        return noCoreReason(libretro::Core::FbNeo);
    // A game of the folder FinalBurn Neo plays: a zip or a 7z, of its list,
    // by the name it looks for.
    if (!m_sets.contains(set))
        return QStringLiteral("%1 isn't in your games folder").arg(set);
    if (m_folders.contains(set))
        return fbneoFolderReason();
    if (!fbneoHas(set))
        return m_fbneoMachines.contains(set) ? looksForLowerCase(QStringLiteral("FinalBurn Neo"), set)
                                             : noFbneoGameReason(set);
    // Its files whole, as far as Check ROMs found: RetroArch with one
    // missing hosts or joins nothing.
    if (fbneoRoms(set) == -1)
        return QStringLiteral("Files of it are missing for FinalBurn Neo, as Settings → Arcade → Check ROMs found");
    return netplayTooBig(set, lanCore, hosting);
}

const ArcadeBackend::RecompEngine *ArcadeBackend::netRecomp(const QString &set, bool lan) const {
    // The engine the game plays in here, Auto's or the one chosen for it,
    // where its project plays over that network; else RetroArch's, as a
    // game MAME plays here is over the network.
    const RecompEngine *engine = recompOf(engineOf(set));
    if (!engine || !recompOn(engine->project.id))
        return nullptr;
    const bool plays = lan ? recompnet::playsOnLan(engine->project) : recompnet::playsOnline(engine->project);
    return plays ? engine : nullptr;
}

bool ArcadeBackend::recompPlaysNet(bool lan) const {
    return std::any_of(m_recomps.cbegin(), m_recomps.cend(), [this, lan](const auto &engine) {
        return recompOn(engine->project.id)
               && (lan ? recompnet::playsOnLan(engine->project) : recompnet::playsOnline(engine->project));
    });
}

QString ArcadeBackend::netEngine(const QString &set, bool lan) const {
    const RecompEngine *engine = netRecomp(set, lan);
    return engine                                 ? engine->project.id
           : hostCore(set) == libretro::Core::Tad ? QStringLiteral("tadrecomp")
                                                  : QStringLiteral("fbneo");
}

libretro::Core ArcadeBackend::hostCore(const QString &set) const {
    // TAD reComp's core for its games, those that TAD reComp's programs play
    // here too: they have no netcode of their own, and the core is the same
    // board over the network.
    const QString engine = engineOf(set);
    if (engine == QLatin1String("tadrecomp") || (recompOf(engine) && tadHere(set)))
        return libretro::Core::Tad;
    return libretro::Core::FbNeo;
}

QVariantMap ArcadeBackend::hostPassword(const QString &set) const {
    const RecompEngine *online = m_onlinePlay ? netRecomp(set, false) : nullptr;
    const RecompEngine *lan = m_lanPlay ? netRecomp(set, true) : nullptr;
    const RecompEngine *engine = online ? online : lan;
    if (!engine)
        return { { QStringLiteral("taken"), true }, { QStringLiteral("note"), QString() } };
    const QString &name = engine->project.name;
    // Online, a match out of its lobby, which only those given its code
    // join: the password itself goes nowhere. On the local network, where
    // OSD/OS announces it, nothing of the kind.
    const bool unlisted = online && online->project.onlineUnlisted;
    QString note;
    if (unlisted) {
        note = QStringLiteral("%1 takes no password: with one set, Host Online Game hosts it out of the lobby, "
                              "joined only with the code the game shows").arg(name);
        if (lan)
            note += QStringLiteral("; Host LAN Game takes none");
    } else if (online) {
        note = QStringLiteral("%1 can't take a password: its games are hosted for anyone to join").arg(name);
    } else {
        note = QStringLiteral("%1 can't take a password on the local network").arg(name);
    }
    return { { QStringLiteral("taken"), unlisted }, { QStringLiteral("note"), note } };
}

bool ArcadeBackend::canHost(const QString &set) const {
    if (!m_onlinePlay)
        return false;
    // A recomp engine's game, in its program, through its service.
    if (netRecomp(set, false))
        return true;
    return netplayRefusal(set, hostCore(set), true).isEmpty();
}

bool ArcadeBackend::hostGame(const QString &set, const QString &password) {
    if (const RecompEngine *engine = m_onlinePlay ? netRecomp(set, false) : nullptr)
        return hostRecomp(set, *engine, false, password);
    return playRetroArch(set, libretro::Launch::Netplay::Host, QString(), -1, 0, libretro::Launch::Layout::Classic,
                         hostCore(set), 0, password);
}

bool ArcadeBackend::joinRoom(int id, const QString &password) {
    if (id >= kRecompRoomBase) {
        // A recomp engine's match: joined by its code, or watched, under way.
        for (const auto &engine : m_recomps) {
            for (const recompnet::Match &match : std::as_const(engine->matches)) {
                if (engine->matchIds.value(match.code) != id)
                    continue;
                const QString set = recompSetOf(*engine, match.game);
                if (!m_onlinePlay || set.isEmpty() || !recompMatchRow(*engine, match, id))
                    break;
                recompnet::Play play;
                play.way = match.watching ? recompnet::Way::Watch : recompnet::Way::Join;
                play.code = match.code;
                return joinRecomp(*engine, set, play);
            }
        }
        m_lastError = QStringLiteral("The game is no longer in its lobby");
        return false;
    }
    for (const libretro::Room &room : std::as_const(m_rooms)) {
        if (room.id == id)
            return playRetroArch(room.game, libretro::Launch::Netplay::Join, room.joinAddress, -1, 0,
                                 libretro::Launch::Layout::Classic,
                                 libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo), 0, password);
    }
    m_lastError = QStringLiteral("The game is no longer in RetroArch's lobby");
    return false;
}

QString ArcadeBackend::recompName(bool lan) const {
    if (!m_onlineName.isEmpty())
        return m_onlineName;
    return lan ? device::name() : QString();
}

int ArcadeBackend::recompDelay(bool lan) const {
    if (m_recompDelay >= 0)
        return m_recompDelay;
    if (!lan)
        return -1;
    return (m_overWifi ? *m_overWifi : LanRooms::overWifi()) ? 2 : 1;
}

bool ArcadeBackend::joinRecomp(const RecompEngine &engine, const QString &set, recompnet::Play play) {
    m_lastError.clear();
    const recomp::Game *game = recompCatalog(engine.project.id).gameOf(set);
    if (!game) {
        m_lastError = QStringLiteral("%1 doesn't play this game").arg(engine.project.name);
        return false;
    }
    const bool lan = play.way == recompnet::Way::LanJoin || play.way == recompnet::Way::LanWatch;
    const bool watching = play.way == recompnet::Way::Watch || play.way == recompnet::Way::LanWatch;
    if (watching && !recompnet::canWatch(engine.project, lan)) {
        m_lastError = QStringLiteral("The game is under way, and %1 lets no one watch it").arg(engine.project.name);
        return false;
    }
    play.name = recompName(lan);
    play.gamePlayers = game->players;
    play.controllers = libretro::localPorts(controllers::playerGuids());
    if (!watching)
        play.delay = recompDelay(lan);
    RecompNet net;
    net.way = play.way;
    net.args = recompnet::arguments(engine.project, play);
    if (net.args.isEmpty()) {
        m_lastError = QStringLiteral("%1 can't join a game this way").arg(engine.project.name);
        return false;
    }
    return playRecomp(set, engine, net);
}

bool ArcadeBackend::hostRecomp(const QString &set, const RecompEngine &engine, bool lan, const QString &password) {
    m_lastError.clear();
    const recomp::Project &project = engine.project;
    const recomp::Game *game = recompCatalog(project.id).gameOf(set);
    if (!game) {
        m_lastError = QStringLiteral("%1 doesn't play this game").arg(project.name);
        return false;
    }
    // A password: online, a match out of the lobby, which only those given
    // the code its game shows join, where the project hosts one; the
    // password itself goes nowhere. Nothing of the kind on the local network.
    if (!password.isEmpty() && (lan || !project.onlineUnlisted)) {
        m_lastError = lan ? QStringLiteral("%1 takes no password on the local network: set Host Password to None "
                                           "to host it here").arg(project.name)
                          : QStringLiteral("%1 can't take a password: set Host Password to None to host it")
                                .arg(project.name);
        return false;
    }
    recompnet::Play play;
    play.way = lan ? recompnet::Way::LanHost : password.isEmpty() ? recompnet::Way::Host : recompnet::Way::Unlisted;
    play.name = recompName(lan);
    play.gamePlayers = game->players;
    play.controllers = libretro::localPorts(controllers::playerGuids());
    play.delay = recompDelay(lan);
    RecompNet net;
    net.way = play.way;
    net.args = recompnet::arguments(project, play);
    if (net.args.isEmpty()) {
        m_lastError = QStringLiteral("%1 can't host a game this way").arg(project.name);
        return false;
    }
    if (lan) {
        // What the other machines' LAN Games list it as: the name it goes by
        // there (this device's, else OSD/OS's), whether viewers are let in
        // (the project's default, as hosted).
        recompnet::Announcement announce;
        announce.engine = project.id;
        announce.game = game->id;
        announce.set = set;
        announce.version = recompVersion(engine);
        announce.name = play.name.isEmpty() ? QStringLiteral("OSD-OS") : play.name;
        announce.port = project.lanPort;
        announce.players = game->players;
        announce.spectators = recompnet::canWatch(project, true) && !project.onlineSpectators.isEmpty();
        net.announce = announce;
    }
    return playRecomp(set, engine, net);
}

bool ArcadeBackend::announcingLan() const {
    return m_lan->announcing();
}

QString ArcadeBackend::recompVersion(const RecompEngine &engine) const {
    const QString version = recompSourceVersion(engine);
    return version.isEmpty() ? engine.project.version : version;
}

QString ArcadeBackend::recompSourceVersion(const RecompEngine &engine) const {
    // Read once while where the programs are is known (programs()): for a
    // second, or until they are looked for anew, as an installer or a
    // removal ends or the folder is read, so an engine installed, updated or
    // removed is read again.
    const QString &id = engine.project.id;
    if (!recompInstalled(id))
        return QString();
    if (const auto known = m_programs.recompVersions.constFind(id); known != m_programs.recompVersions.cend())
        return *known;
    const bool packaged = m_programs.recompPackaged.contains(id);
    const QString version = packaged ? recomp::packagedVersion(engine.project, libretro::packageShareFolder())
                                     : recomp::installedVersion(engine.project, recompFolder(engine), recompSystem());
    m_programs.recompVersions.insert(id, version);
    m_programs.recompOnlineVersions.insert(
        id, packaged ? recomp::packagedOnlineVersion(engine.project, libretro::packageShareFolder())
                     : recomp::installedOnlineVersion(engine.project, recompFolder(engine), recompSystem()));
    return version;
}

QString ArcadeBackend::recompOnlineVersion(const RecompEngine &engine) const {
    // (which reads both)
    const QString version = recompVersion(engine);
    const QString online = m_programs.recompOnlineVersions.value(engine.project.id);
    return online.isEmpty() ? version : online;
}

QStringList ArcadeBackend::recompFormats(const RecompEngine &engine) const {
    QStringList formats = engine.project.romFormats;
    if (recompVersion(engine) != engine.project.version)
        formats.removeAll(QStringLiteral("7z"));
    return formats;
}

QString ArcadeBackend::recompSetOf(const RecompEngine &engine, const QString &game, const QString &preferred) const {
    const recomp::Catalog &catalog = recompCatalog(engine.project.id);
    const bool here = recompOn(engine.project.id);
    const auto ofGame = [&](const QString &set) {
        const recomp::Game *g = catalog.gameOf(set);
        return g && g->id == game && m_sets.contains(set) && (!here || recompPlays(engine.project.id, set));
    };
    if (!preferred.isEmpty() && ofGame(preferred))
        return preferred;
    QString first;
    for (auto it = catalog.bySet.cbegin(); it != catalog.bySet.cend(); ++it) {
        if ((first.isEmpty() || it.key() < first) && ofGame(it.key()))
            first = it.key();
    }
    return first;
}

void ArcadeBackend::setRecompService(const QString &engine, const QUrl &url) {
    if (RecompEngine *e = recompOf(engine)) {
        forgetRecompLobby(*e);
        e->service = url.toString();
    }
}

bool ArcadeBackend::canHostLan(const QString &set) const {
    if (!m_lanPlay)
        return false;
    if (netRecomp(set, true))
        return true;
    if (hostCore(set) == libretro::Core::Tad)
        return netplayRefusal(set, libretro::Core::Tad, true).isEmpty();
    // A CV1000 game is hosted on OSD/OS's LAN core alone: without it, not
    // offered, as hosting it would only fail (playRetroArch()).
    const bool lanCore = playsOnLanCore(set);
    if (lanCore && libretro::lanCorePath(m_dataRoot).isEmpty())
        return false;
    return netplayRefusal(set, lanCore ? libretro::Core::Lan : libretro::Core::FbNeo, true).isEmpty();
}

QString ArcadeBackend::hostAdvice(const QString &set) const {
    // The interfaces only where the advice may hang on them.
    if (!m_lanFollow || (!set.isEmpty() && netRecomp(set, true)))
        return QString();
    const bool wifi = m_board != board::Family::Pi4 && (m_overWifi ? *m_overWifi : LanRooms::overWifi());
    return libretro::hostAdvice(m_lanFollow, m_board, wifi);
}

bool ArcadeBackend::hostLanGame(const QString &set, const QString &password) {
    if (const RecompEngine *engine = m_lanPlay ? netRecomp(set, true) : nullptr)
        return hostRecomp(set, *engine, true, password);
    return playRetroArch(set, libretro::Launch::Netplay::LanHost, QString(), -1, 0, libretro::Launch::Layout::Classic,
                         hostCore(set), 0, password);
}

bool ArcadeBackend::joinLanRoom(int id, const QString &password) {
    for (const libretro::Room &room : m_lan->rooms()) {
        if (room.id != id)
            continue;
        if (running()) {
            m_lastError = QStringLiteral("A game is still running");
            return false;
        }
        // A recomp engine's game another OSD/OS hosts: joined at its host's
        // address and port in the engine's program, or watched, under way;
        // the two of the same version alone.
        if (!room.engine.isEmpty()) {
            const RecompEngine *engine = recompOf(room.engine);
            if (engine && !recompOn(room.engine)) {
                m_lastError = recompMissing(*engine);
                return false;
            }
            const QString set = engine ? recompSetOf(*engine, room.rom, room.game) : QString();
            if (!engine || set.isEmpty() || !recompnet::playsOnLan(engine->project)) {
                m_lastError = QStringLiteral("No game of yours plays it: %1 isn't installed, or doesn't play the set")
                                  .arg(engine ? engine->project.name : room.engine);
                return false;
            }
            if (const QString yours = recompVersion(*engine); bareVersion(yours) != bareVersion(room.coreVersion)) {
                m_lastError = QStringLiteral("Its %1 is %2, yours %3: the two can't play together")
                                  .arg(engine->project.name, room.coreVersion, yours);
                return false;
            }
            recompnet::Play play;
            play.way = room.playing ? recompnet::Way::LanWatch : recompnet::Way::LanJoin;
            play.address = room.joinAddress.section(QLatin1Char('|'), 0, 0);
            play.port = room.joinAddress.section(QLatin1Char('|'), 1, 1).toInt();
            return joinRecomp(*engine, set, play);
        }
        // Said before the host's OSD/OS is asked for ports it would give
        // for nothing.
        if (const QString problem = libretro::passwordProblem(password); !problem.isEmpty()) {
            m_lastError = problem;
            return false;
        }
        // This machine's ports asked of the host's OSD/OS first, the game
        // started once it has answered, or hasn't; a host that can't be
        // asked at all is joined at once, on RetroArch's own terms. On
        // OSD/OS's LAN core and TAD reComp's a port for every controller,
        // else one (playRetroArch()).
        const libretro::Core core = libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo);
        m_pendingJoin = PendingJoin{ room.game, room.joinAddress, room.joinAddress.section(QLatin1Char('|'), 0, 0),
                                     core, password };
        if (m_lan->askForPorts(m_pendingJoin->host,
                               core != libretro::Core::FbNeo ? libretro::localPorts(controllers::playerGuids()) : 1)) {
            // Running from now (running()), as a recomp game waiting on its
            // set's copy is: the menus rest, downloads wait.
            emit runningChanged();
            return true;
        }
        const PendingJoin join = *std::exchange(m_pendingJoin, std::nullopt);
        return playRetroArch(join.game, libretro::Launch::Netplay::LanJoin, join.joinAddress, -1, 0,
                             libretro::Launch::Layout::Classic, join.core, 0, join.password);
    }
    m_lastError = QStringLiteral("The game is no longer hosted on this network");
    return false;
}

void ArcadeBackend::startPendingJoin(const std::optional<libretro::PortRange> &ports,
                                     libretro::Launch::Layout layout) {
    if (!m_pendingJoin)
        return;
    const PendingJoin join = *std::exchange(m_pendingJoin, std::nullopt);
    if (!ports)
        qInfo("[Arcade] %s doesn't say which ports are taken: RetroArch is asked for them", qPrintable(join.host));
    const int first = ports ? ports->first : -1;
    if (playRetroArch(join.game, libretro::Launch::Netplay::LanJoin, join.joinAddress, first, ports ? ports->players : 0,
                      ports ? layout : libretro::Launch::Layout::Classic, join.core, 0, join.password)) {
        m_lan->setClaimedFrom(first > 0 ? join.host : QString());
        return;
    }
    if (first > 0)
        m_lan->releaseClaim(join.host);
    // Not started after all, said so as a game that ended: the last game's
    // output isn't this one's, and nothing runs any more.
    m_launcher->clearOutput();
    emit runningChanged();
    emit finished(1, QStringLiteral("failed_to_start"), m_lastError);
    // What MAME was held back from while it waited (mameMayRun()), as after
    // a game.
    resumeMame();
}

void ArcadeBackend::setLanDiscovery(const QString &address, quint16 port) {
    m_lan->setDiscovery(address, port);
}

void ArcadeBackend::setLanListenTime(int ms) {
    m_lan->setListenTime(ms);
}

void ArcadeBackend::setLanClaimPort(quint16 port) {
    m_lan->setClaimPort(port);
}

QVariantMap ArcadeBackend::getInfo(const QList<lanfiles::File> &files, const std::optional<LanEngine> &engine) {
    QStringList names;
    for (const lanfiles::File &file : files)
        names << file.name;
    QVariantMap get{ { QStringLiteral("size"), lanfiles::bytesOf(files) }, { QStringLiteral("files"), names } };
    if (engine) {
        get.insert(QStringLiteral("engine"), engine->name);
        get.insert(QStringLiteral("engineSize"), engine->size);
    }
    return get;
}

QString ArcadeBackend::getSays(const QList<lanfiles::File> &files) {
    // "mslug.zip and neogeo.zip, 12 MB".
    QStringList names;
    for (const lanfiles::File &file : files)
        names << file.name;
    const QString last = names.takeLast();
    return QStringLiteral("%1, %2 MB")
        .arg(names.isEmpty() ? last : names.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last)
        .arg(std::max<qint64>(1, (lanfiles::bytesOf(files) + 500000) / 1000000));
}

QString ArcadeBackend::engineSays(const LanEngine &engine) {
    if (engine.off)
        return QStringLiteral("%1 is off here: it is turned on too").arg(engine.name);
    return engine.here.isEmpty()
               ? QStringLiteral("%1 isn't installed here: it is downloaded too (%2)").arg(engine.name, engine.size)
               : QStringLiteral("Its %1 is newer than yours, %2: it is downloaded too (%3)").arg(engine.name, engine.here, engine.size);
}

QVariantList ArcadeBackend::lanRooms() const {
    QVariantList list;
    if (!m_lanPlay || m_lan->rooms().isEmpty())
        return list;
    const bool ready = fbneoReady();
    const bool tadHere = tadReady();
    const QDateTime now = QDateTime::currentDateTimeUtc();
    // Whether OSD/OS's own core is here, looked for once (two files' worth).
    const bool lanCoreHere = ready && !libretro::lanCorePath(m_dataRoot).isEmpty();
    for (const libretro::Room &room : m_lan->rooms()) {
        // A recomp engine's game another OSD/OS announced: listed where an
        // engine here plays it, or could (recompLanRow()), FinalBurn Neo or
        // not.
        if (!room.engine.isEmpty()) {
            if (const std::optional<QVariantMap> row = recompLanRow(room))
                list << *row;
            continue;
        }
        // TAD reComp's, where it is here; else FinalBurn Neo's.
        // One whose engine isn't here is listed where that can be had.
        const libretro::Core core = libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo);
        const bool tad = core == libretro::Core::Tad;
        const bool engineHere = tad ? tadHere : ready;
        const std::optional<LanEngine> engine = engineHere ? std::nullopt : lanEngineFor(room);
        if (!engineHere && !engine)
            continue;
        // As rooms(): a game in the folder its core plays, whole as far as
        // Check ROMs found, with the memory to join it on the core it is
        // hosted with (netplayRefusal()), with a password or without. One on
        // OSD/OS's own core while it isn't here is listed all the same,
        // saying so.
        const bool lanCore = core == libretro::Core::Lan;
        // One that isn't, where its host sends the files it lacks here.
        const bool mine = engineHere ? netplayRefusal(room.game, core, false).isEmpty()
                          : tad      ? tadHas(room.game)
                                     : fbneoHas(room.game);
        const QList<lanfiles::File> files = mine ? QList<lanfiles::File>() : lanGameFiles(room);
        if (!mine && files.isEmpty())
            continue;
        const bool get = !mine || engine;
        // What its host answered with, as the lobby's rooms are told of
        // (FinalBurn Neo is ready, so ours are what is known of them; a room
        // of OSD/OS's LAN core, against that core, and whether it is here,
        // coreHere), and where it is joined: its host's
        // address on this network, and the game's file in the folder.
        const bool coreHere = !lanCore || lanCoreHere;
        QVariantMap info = roomInfo(room, now, coreHere,
                                    tad ? m_tadCoreVersion : lanCore ? m_lanCoreVersion : m_coreVersion,
                                    m_retroarchVersion);
        info.insert(QStringLiteral("coreHere"), coreHere);
        info.insert(QStringLiteral("address"), room.joinAddress.section(QLatin1Char('|'), 0, 0));
        info.insert(QStringLiteral("file"), mine ? m_sets.value(room.game) : QString());
        const QString title = mine ? titleOf(room.game) : lanTitle(room);
        if (get) {
            info.insert(QStringLiteral("title"), title);
            info.insert(QStringLiteral("set"), QString());
            info.insert(QStringLiteral("get"), getInfo(files, engine));
        }
        QVariantMap row{ { QStringLiteral("id"), room.id }, { QStringLiteral("set"), get ? QString() : room.game },
                         { QStringLiteral("title"), title }, { QStringLiteral("host"), room.host },
                         { QStringLiteral("detail"), lanDetail(room, files, engine) },
                         // (typed as it is joined, once it is here)
                         { QStringLiteral("password"), !get && room.asksPassword() },
                         { QStringLiteral("engine"), tad ? QStringLiteral("tadrecomp") : QStringLiteral("fbneo") },
                         { QStringLiteral("tag"), QLatin1String(kRetroArchTag) }, { QStringLiteral("info"), info } };
        if (get)
            row.insert(QStringLiteral("get"), true);
        list << row;
    }
    return list;
}

QVariantList ArcadeBackend::rooms() const {
    QVariantList list;
    if (!m_onlinePlay)
        return list;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const libretro::Room &room : m_rooms) {
        // A game in the folder its core plays (FinalBurn Neo's, or TAD
        // reComp's), whole as far as Check ROMs found, with the memory to
        // join it (netplayRefusal(), which says the core isn't ready), with a
        // password (typed as it is joined) or without; with what the lobby
        // says of it, as lobby() has it (the core is ready, so ours are what
        // is known of them).
        const bool tad = libretro::coreNamed(room.core) == libretro::Core::Tad;
        if (!netplayRefusal(room.game, tad ? libretro::Core::Tad : libretro::Core::FbNeo, false).isEmpty())
            continue;
        list << QVariantMap{ { QStringLiteral("id"), room.id }, { QStringLiteral("set"), room.game },
                             { QStringLiteral("title"), titleOf(room.game) },
                             { QStringLiteral("host"), room.host }, { QStringLiteral("country"), room.country },
                             { QStringLiteral("password"), room.asksPassword() },
                             { QStringLiteral("engine"), tad ? QStringLiteral("tadrecomp") : QStringLiteral("fbneo") },
                             { QStringLiteral("tag"), QLatin1String(kRetroArchTag) },
                             { QStringLiteral("info"), roomInfo(room, now, true, tad ? m_tadCoreVersion : m_coreVersion,
                                                                m_retroarchVersion) } };
    }
    // Beside them, each recomp engine's matches its lobby lists, of the
    // folder's games it plays (recompMatchRow()).
    for (const auto &engine : m_recomps) {
        if (engine->matches.isEmpty() || !recompOn(engine->project.id))
            continue;
        for (const recompnet::Match &match : std::as_const(engine->matches)) {
            if (const std::optional<QVariantMap> row = recompMatchRow(*engine, match, engine->matchIds.value(match.code)))
                list << *row;
        }
    }
    return list;
}

std::optional<QVariantMap> ArcadeBackend::recompMatchRow(const RecompEngine &engine, const recompnet::Match &match,
                                                         int id) const {
    const recomp::Project &project = engine.project;
    // A game of the folder the engine plays, its check passed; at the version
    // installed here, as a program joins none of another; and a match under
    // way only where the project lets viewers in.
    const QString set = recompSetOf(engine, match.game);
    const QString yours = recompOnlineVersion(engine);
    if (set.isEmpty() || bareVersion(match.version) != bareVersion(yours)
        || (match.watching && !recompnet::canWatch(project, false)))
        return std::nullopt;
    const recomp::Game *game = recompCatalog(project.id).gameOf(set);
    const QString host = match.name.isEmpty() ? QStringLiteral("?") : match.name;
    const QVariantMap info{ { QStringLiteral("kind"), QStringLiteral("recomp") },
                            { QStringLiteral("id"), id },
                            { QStringLiteral("engine"), project.id },
                            { QStringLiteral("core"), project.name },
                            { QStringLiteral("tag"), project.tag },
                            { QStringLiteral("title"), titleOf(set) },
                            { QStringLiteral("hostTitle"), match.title },
                            { QStringLiteral("set"), set },
                            { QStringLiteral("file"), m_sets.value(set) },
                            { QStringLiteral("game"), match.game },
                            { QStringLiteral("host"), host },
                            { QStringLiteral("code"), recompnet::spacedCode(match.code) },
                            { QStringLiteral("version"), match.version },
                            { QStringLiteral("yourVersion"), yours },
                            { QStringLiteral("minutes"), match.waiting / 60 },
                            { QStringLiteral("watching"), match.watching },
                            { QStringLiteral("action"), match.watching ? QStringLiteral("watch") : QStringLiteral("join") },
                            { QStringLiteral("players"), game ? game->players : 2 },
                            { QStringLiteral("joinable"), true },
                            { QStringLiteral("why"), QString() },
                            { QStringLiteral("lan"), false } };
    return QVariantMap{ { QStringLiteral("id"), id }, { QStringLiteral("set"), set },
                        { QStringLiteral("title"), titleOf(set) }, { QStringLiteral("host"), host },
                        { QStringLiteral("country"), QString() }, { QStringLiteral("password"), false },
                        { QStringLiteral("engine"), project.id }, { QStringLiteral("tag"), project.tag },
                        { QStringLiteral("watch"), match.watching }, { QStringLiteral("info"), info } };
}

QString ArcadeBackend::recompMissing(const RecompEngine &engine) const {
    if (recompInstalled(engine.project.id))
        return QStringLiteral("It plays in %1, which is off here: Settings → Arcade → %1").arg(engine.project.name);
    return (recompOffered(engine) ? QStringLiteral("It plays in %1, which isn't installed here: Settings → Arcade → %1")
                                  : QStringLiteral("It plays in %1, which has no release for this machine"))
        .arg(engine.project.name);
}

std::optional<QVariantMap> ArcadeBackend::recompLanRow(const libretro::Room &room) const {
    const RecompEngine *engine = recompOf(room.engine);
    if (!engine || !recompnet::playsOnLan(engine->project))
        return std::nullopt;
    const recomp::Project &project = engine->project;
    const bool here = recompOn(project.id);
    // A game of the folder the engine plays, the host's set where it is one;
    // under way, only where the project lets viewers in, which watch it.
    const QString set = recompSetOf(*engine, room.rom, room.game);
    const bool watch = room.playing;
    if (watch && !(room.watchable && recompnet::canWatch(project, true)))
        return std::nullopt;
    // One that isn't in the folder, where its host sends its files.
    const QList<lanfiles::File> files = set.isEmpty() ? lanGameFiles(room) : QList<lanfiles::File>();
    if (set.isEmpty() && files.isEmpty())
        return std::nullopt;
    const recomp::Game *game = recompCatalog(project.id).gameOf(set.isEmpty() ? room.game : set);
    const QString title = set.isEmpty() ? lanTitle(room) : titleOf(set);
    const QString yours = here ? recompVersion(*engine) : QString();
    const bool same = here && bareVersion(room.coreVersion) == bareVersion(yours);
    // The engine first, where it isn't here, or is older than its host's.
    const std::optional<LanEngine> needs = lanEngineFor(room);
    const QString address = room.joinAddress.section(QLatin1Char('|'), 0, 0);
    const bool get = needs || (same && set.isEmpty());
    const QString why = needs   ? engineSays(*needs)
                        : !here ? recompOffered(*engine) && !recompInstalled(project.id)
                                      ? QStringLiteral("Its %1 is %2, and this OSD/OS has %3: the two can't play together")
                                            .arg(project.name, room.coreVersion, project.version)
                                      : recompMissing(*engine)
                        : !same ? QStringLiteral("Its %1 is %2, yours %3: the two can't play together")
                                      .arg(project.name, room.coreVersion, yours)
                        : get ? QStringLiteral("It isn't in your games folder: its host sends it")
                              : QString();
    // What the line under the list says: who hosts it and where, the file,
    // or what there is to download, and the versions.
    const QString detail = QStringList{ QStringLiteral("Hosted by %1 at %2 on this network")
                                            .arg(room.host.isEmpty() ? QStringLiteral("someone") : room.host, address),
                                        !set.isEmpty() ? m_sets.value(set)
                                        : get ? QStringLiteral("Not in your games folder: %1 to download").arg(getSays(files))
                                              : QStringLiteral("Not in your games folder"),
                                        same ? QStringLiteral("%1 %2, the same as yours").arg(project.name, yours) : why }
                               .join(QStringLiteral(" • "));
    QVariantMap info{ { QStringLiteral("kind"), QStringLiteral("recomp") },
                            { QStringLiteral("id"), room.id },
                            { QStringLiteral("engine"), project.id },
                            { QStringLiteral("engineHere"), here },
                            { QStringLiteral("core"), project.name },
                            { QStringLiteral("tag"), project.tag },
                            { QStringLiteral("title"), title },
                            { QStringLiteral("set"), set },
                            { QStringLiteral("file"), m_sets.value(set) },
                            { QStringLiteral("game"), room.rom },
                            { QStringLiteral("host"), room.host },
                            { QStringLiteral("address"), address },
                            { QStringLiteral("port"), room.joinAddress.section(QLatin1Char('|'), 1, 1).toInt() },
                            { QStringLiteral("version"), room.coreVersion },
                            { QStringLiteral("yourVersion"), yours },
                            { QStringLiteral("minutes"), -1 },
                            { QStringLiteral("watching"), watch },
                            { QStringLiteral("action"), watch ? QStringLiteral("watch") : QStringLiteral("join") },
                            { QStringLiteral("players"), game ? game->players : room.players },
                            { QStringLiteral("joinable"), same && !get },
                            { QStringLiteral("why"), why },
                            { QStringLiteral("lan"), true } };
    if (get)
        info.insert(QStringLiteral("get"), getInfo(files, needs));
    QVariantMap row{ { QStringLiteral("id"), room.id }, { QStringLiteral("set"), get ? QString() : set },
                     { QStringLiteral("title"), title }, { QStringLiteral("host"), room.host },
                     { QStringLiteral("detail"), detail }, { QStringLiteral("password"), false },
                     { QStringLiteral("engine"), project.id }, { QStringLiteral("tag"), project.tag },
                     { QStringLiteral("watch"), watch }, { QStringLiteral("info"), info } };
    if (get)
        row.insert(QStringLiteral("get"), true);
    return row;
}

// --- A LAN game's files, sent and downloaded (LanFiles.h) ---

QStringList ArcadeBackend::fbneoFamily(const QString &set) const {
    QStringList family{ set };
    for (QString at = set;;) {
        const auto machine = m_fbneoMachines.constFind(at);
        if (machine == m_fbneoMachines.constEnd())
            return family;
        at = machine->romOf.isEmpty() ? machine->cloneOf : machine->romOf;
        if (at.isEmpty() || family.contains(at))
            return family;
        family << at;
    }
}

QString ArcadeBackend::archiveOf(const QString &set) const {
    if (m_sets.contains(set))
        return m_folders.contains(set) ? QString() : m_gamesFolder + QLatin1Char('/') + m_sets.value(set);
    if (const QString bios = otherFolder(QStringLiteral("bios")); !bios.isEmpty()) {
        const QFileInfoList files = QDir(bios).entryInfoList({ QStringLiteral("*.zip"), QStringLiteral("*.7z") }, QDir::Files);
        for (const QFileInfo &file : files) {
            if (lanfiles::setOf(file.fileName()) == set)
                return file.filePath();
        }
    }
    return QString();
}

void ArcadeBackend::serveLanGame(const QString &set, libretro::Core core, const QString &recomp) {
    const int serving = ++m_lanServing;
    if (!m_lanShare)
        return;
    const auto serve = [this, set, serving, title = titleOf(set)](const QStringList &paths) {
        // The game over, or the setting off, by the time they were found.
        if (serving != m_lanServing)
            return;
        lanfiles::Game game{ set, title, {} };
        for (const QString &path : paths) {
            // By its set's name, as every engine looks for it.
            const QString name = lanfiles::setOf(path) + QLatin1Char('.') + QFileInfo(path).suffix().toLower();
            const lanfiles::File file = lanfiles::fileAt(path, name);
            if (file.size > 0 && lanfiles::isArchiveName(name) && game.files.size() < lanfiles::kMostFiles)
                game.files << file;
        }
        if (!game.files.isEmpty() && lanfiles::setOf(game.files.constFirst().name) == set)
            m_lanFiles->start(game, m_lan->claimPort());
    };
    // FinalBurn Neo's: the set, its parent and its BIOS, as its list has them.
    if (recomp.isEmpty() && core != libretro::Core::Tad) {
        QStringList paths;
        for (const QString &of : fbneoFamily(set)) {
            if (const QString path = archiveOf(of); !path.isEmpty())
                paths << path;
        }
        serve(paths);
        return;
    }
    // A recomp engine's, and TAD reComp's core's by its programs' list: those
    // its check finds the files in, read off the app's thread. A mod of
    // TAD's is whole in its own.
    const QString path = archiveOf(set);
    const RecompEngine *engine = recompOf(recomp.isEmpty() ? QStringLiteral("tadprograms") : recomp);
    const recomp::Game *game = engine ? recompCatalog(engine->project.id).gameOf(set) : nullptr;
    if (path.isEmpty() || !game) {
        serve({ path });
        return;
    }
    const QStringList formats = recomp.isEmpty() ? QStringList{ QStringLiteral("zip") } : recompFormats(*engine);
    whenDone(QtConcurrent::run([game = *game, set, path, formats] { return recomp::archivesOf(game, set, path, formats); }),
             [serve, path](const QStringList &paths) { serve(paths.isEmpty() ? QStringList{ path } : paths); });
}

void ArcadeBackend::stopLanFiles() {
    ++m_lanServing;
    m_lanFiles->stop();
}

quint16 ArcadeBackend::lanFilesPort() const {
    return m_lanFiles->port();
}

std::optional<ArcadeBackend::LanEngine> ArcadeBackend::lanEngineFor(const libretro::Room &room) const {
#ifdef OSDOS_MINIZIP
    if (!room.engine.isEmpty()) {
        const RecompEngine *engine = recompOf(room.engine);
        if (!engine)
            return std::nullopt;
        const recomp::Project &project = engine->project;
        const QString here = recompInstalled(project.id) ? recompVersion(*engine) : QString();
        // Here in its host's version: turned on, where it is off.
        if (!here.isEmpty() && bareVersion(here) == bareVersion(room.coreVersion))
            return recompOn(project.id) ? std::nullopt
                                        : std::optional<LanEngine>({ project.id, project.name, QString(), here, true });
        // Its download is this OSD/OS's version of it (engines.env): only
        // where that is its host's too does it help.
        if (programs().recompPackaged.contains(room.engine) || !recompDownloadable(*engine)
            || bareVersion(room.coreVersion) != bareVersion(project.version))
            return std::nullopt;
        return LanEngine{ project.id, project.name, project.size, here };
    }
    // RetroArch's: RetroArch itself (Windows), then FinalBurn Neo's core. The
    // others come with OSD/OS alone.
    const libretro::Core core = libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo);
    const bool coreHere = core == libretro::Core::Tad ? !programs().tadCore.isEmpty()
                          : core == libretro::Core::Lan ? !libretro::lanCorePath(m_dataRoot).isEmpty() && !programs().core.isEmpty()
                                                        : !programs().core.isEmpty();
    const bool canGetCore = core == libretro::Core::FbNeo
                            && (!m_fbneoCoreArchive.isEmpty() || !FbneoInstaller::defaultSource().core.isEmpty());
    if (!coreHere && !canGetCore)
        return std::nullopt;
    if (programs().retroarch.isEmpty())
        return ProgramInstaller::retroarch(m_dataRoot).available
                   ? std::optional<LanEngine>({ QStringLiteral("retroarch"), QStringLiteral("RetroArch"),
                                                QStringLiteral("some 200 MB"), QString() })
                   : std::nullopt;
    if (!coreHere)
        return LanEngine{ QStringLiteral("fbneo"), QStringLiteral("FinalBurn Neo"), QStringLiteral("some 35 MB"), QString() };
#else
    Q_UNUSED(room)
#endif
    return std::nullopt;
}

bool ArcadeBackend::canGetLanEngine() const {
    return std::any_of(m_recomps.cbegin(), m_recomps.cend(), [this](const auto &engine) {
        return recompnet::playsOnLan(engine->project) && recompDownloadable(*engine);
    });
}

QSet<QString> ArcadeBackend::lanGameSets(const libretro::Room &room) const {
    // A set's own folder, or a file no engine opens, is in its way.
    if (room.game.isEmpty() || m_folders.contains(room.game) || m_misnamed.contains(room.game))
        return {};
    QStringList sets;
    const auto ofCatalog = [&sets, &room](const recomp::Game &game) {
        sets << room.game << game.own.set << game.parents;
        for (const recomp::Variant &other : game.others)
            sets << other.set;
    };
    if (!room.engine.isEmpty()) {
        const RecompEngine *engine = recompOf(room.engine);
        if (!engine || !recompnet::playsOnLan(engine->project) || !recompSetOf(*engine, room.rom, room.game).isEmpty())
            return {};
        const recomp::Game *game = recompCatalog(room.engine).gameOf(room.game);
        if (!game || game->id != room.rom)
            return {};
        ofCatalog(*game);
    } else if (libretro::coreNamed(room.core) == libretro::Core::Tad) {
        if ((!tadReady() && !lanEngineFor(room)) || tadHas(room.game)
            || (!libretro::tadPlays(room.game) && libretro::tadModOf(room.game).isEmpty()))
            return {};
        sets << room.game;
        if (const recomp::Game *game = recompCatalog(QStringLiteral("tadprograms")).gameOf(room.game))
            ofCatalog(*game);
    } else {
        const libretro::Core core = libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo);
        const bool lanCore = core == libretro::Core::Lan;
        const bool ready = fbneoReady();
        if (!ready && (!lanEngineFor(room) || fbneoHas(room.game)))
            return {};
        // FinalBurn Neo's list, which says what a game is made of, comes with
        // its core: until then it is as its host says, and gone by again once
        // the list is here (checkLanGame()).
        if (!ready && m_fbneoMachines.isEmpty()) {
            sets << room.game;
            for (const lanfiles::File &file : m_lanOffers.value(room.id).game.value_or(lanfiles::Game()).files)
                sets << lanfiles::setOf(file.name);
            return QSet<QString>(sets.cbegin(), sets.cend());
        }
        if (!m_fbneoMachines.contains(room.game) || (ready && netplayRefusal(room.game, core, false).isEmpty())
            || !netplayTooBig(room.game, lanCore, false).isEmpty()
            || (lanCore && libretro::lanCorePath(m_dataRoot).isEmpty()))
            return {};
        sets = fbneoFamily(room.game);
    }
    sets.removeAll(QString());
    return QSet<QString>(sets.cbegin(), sets.cend());
}

QList<lanfiles::File> ArcadeBackend::lanGameFiles(const libretro::Room &room) const {
    const auto offer = m_lanOffers.constFind(room.id);
    if (offer == m_lanOffers.constEnd() || !offer->game)
        return {};
    const QSet<QString> sets = lanGameSets(room);
    const bool tad = room.engine.isEmpty() && libretro::coreNamed(room.core) == libretro::Core::Tad;
    QList<lanfiles::File> files;
    bool own = m_sets.contains(room.game);
    for (const lanfiles::File &file : offer->game->files) {
        const QString set = lanfiles::setOf(file.name);
        // Here already: in the folder, or for RetroArch in its bios folder,
        // where a recomp engine doesn't look.
        if (!sets.contains(set) || (room.engine.isEmpty() ? !archiveOf(set).isEmpty() : m_sets.contains(set))
            || (tad && !file.name.endsWith(QLatin1String(".zip"))))
            continue;
        own = own || set == room.game;
        files << file;
    }
    return own ? files : QList<lanfiles::File>();
}

LanFetch::RomsOf ArcadeBackend::lanGameRoms(const libretro::Room &room) const {
    const bool tad = room.engine.isEmpty() && libretro::coreNamed(room.core) == libretro::Core::Tad;
    if (!room.engine.isEmpty() || tad) {
        // The files the engine's programs read, of each set it plays: a set
        // beside them it doesn't (a hack's original) has names of theirs with
        // contents of its own, and is asked to be whole alone. So is a mod of
        // TAD's.
        QHash<QString, lanfiles::Roms> sets;
        const recomp::Catalog &catalog = recompCatalog(tad ? QStringLiteral("tadprograms") : room.engine);
        for (const QString &set : lanGameSets(room)) {
            const recomp::Game *game = catalog.gameOf(set);
            if (!game)
                continue;
            lanfiles::Roms &roms = sets[set];
            QSet<QString> anything;
            const auto add = [&roms, &anything](const QList<recomp::File> &files) {
                for (const recomp::File &file : files) {
                    const QString name = file.name.toLower();
                    if (file.crc == 0)
                        anything.insert(name);
                    else
                        roms[name].insert(file.crc);
                }
            };
            QList<recomp::Variant> variants = game->others;
            variants << game->own;
            for (const recomp::Variant &variant : std::as_const(variants)) {
                add(variant.program);
                add(variant.key);
                add(variant.graphics);
            }
            add(game->graphics);
            add(game->soundProgram);
            add(game->samples);
            for (const QString &name : std::as_const(anything))
                roms.remove(name);
        }
        return [sets](const QString &set) { return sets.value(set); };
    }
    // FinalBurn Neo's: each set's own, and those of the sets it takes ROMs
    // from, as one archive may hold them all. Read once for the game's files,
    // which come one after another.
    return [dat = libretro::datPath(m_dataRoot), family = fbneoFamily(room.game),
            read = std::make_shared<std::optional<lanfiles::Roms>>()](const QString &) {
        if (!*read) {
            *read = lanfiles::Roms();
            const QHash<QString, romcheck::DatSet> sets = romcheck::readDat(dat);
            for (const QString &set : family) {
                for (const romcheck::Rom &rom : sets.value(set).roms)
                    (**read)[rom.name.toLower()].insert(rom.crc);
            }
        }
        return **read;
    };
}

QString ArcadeBackend::lanTitle(const libretro::Room &room) const {
    // As the lists here would name it, else as its host does.
    const auto known = [&room](const QHash<QString, mame::Machine> &machines) {
        const auto machine = machines.constFind(room.game);
        return machine == machines.constEnd() ? QString() : machine->description;
    };
    QString name = known(m_machines);
    if (name.isEmpty())
        name = known(m_fbneoMachines);
    if (name.isEmpty() && !room.engine.isEmpty()) {
        if (const recomp::Game *game = recompCatalog(room.engine).gameOf(room.game))
            name = game->name;
    }
    if (name.isEmpty())
        name = m_lanOffers.value(room.id).game.value_or(lanfiles::Game()).title;
    return name.isEmpty() ? room.game : mame::titleOf(name);
}

void ArcadeBackend::askLanGames() {
    QSet<int> heard;
    for (const libretro::Room &room : m_lan->rooms()) {
        heard.insert(room.id);
        if (lanGameSets(room).isEmpty())
            continue;
        // Asked as its room is first heard and the few times after it, as it
        // may still be looking for the files, then once in a while: one that
        // doesn't say is no OSD/OS, or shares no games.
        LanOffer &offer = m_lanOffers[room.id];
        if (!offer.game && (++offer.asked <= 5 || offer.asked % 12 == 0))
            m_lanFetch->ask(room.joinAddress.section(QLatin1Char('|'), 0, 0), m_lan->claimPort());
    }
    for (auto offer = m_lanOffers.begin(); offer != m_lanOffers.end();)
        offer = heard.contains(offer.key()) ? std::next(offer) : m_lanOffers.erase(offer);
}

void ArcadeBackend::takeLanOffer(const QString &address, const std::optional<lanfiles::Game> &game) {
    if (!game || !m_lanPlay)
        return;
    bool taken = false;
    for (const libretro::Room &room : m_lan->rooms()) {
        // Its answer, of the game its room is of: not of another it has gone
        // on to since.
        if (room.joinAddress.section(QLatin1Char('|'), 0, 0) != address || room.game != game->set
            || !m_lanOffers.contains(room.id))
            continue;
        m_lanOffers[room.id].game = game;
        taken = true;
    }
    if (!taken)
        return;
    emit lanRoomsChanged();
    showLanRooms();
}

QVariantMap ArcadeBackend::lanGame(int room) const {
    QVariantMap game;
    // The room as it is listed now: its game to download, or to join.
    for (const QVariant &value : lanRooms()) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("id")).toInt() != room)
            continue;
        const QVariantMap info = row.value(QStringLiteral("info")).toMap();
        const QVariantMap get = info.value(QStringLiteral("get")).toMap();
        const bool joinable = info.value(QStringLiteral("joinable")).toBool();
        game = { { QStringLiteral("state"), !get.isEmpty() ? QStringLiteral("offered")
                                            : joinable     ? QStringLiteral("ready")
                                                           : QStringLiteral("failed") },
                 { QStringLiteral("error"), !get.isEmpty() || joinable ? QString() : info.value(QStringLiteral("why")).toString() },
                 { QStringLiteral("again"), !get.isEmpty() },
                 { QStringLiteral("title"), row.value(QStringLiteral("title")) },
                 { QStringLiteral("host"), row.value(QStringLiteral("host")) },
                 { QStringLiteral("size"), get.value(QStringLiteral("size")) },
                 { QStringLiteral("files"), get.value(QStringLiteral("files")).toStringList() },
                 { QStringLiteral("needs"), get.value(QStringLiteral("engine")).toString() },
                 { QStringLiteral("needsSize"), get.value(QStringLiteral("engineSize")).toString() },
                 { QStringLiteral("set"), row.value(QStringLiteral("set")) },
                 { QStringLiteral("password"), row.value(QStringLiteral("password")) },
                 { QStringLiteral("watch"), row.value(QStringLiteral("watch")).toBool() },
                 { QStringLiteral("engine"), row.contains(QStringLiteral("watch")) ? row.value(QStringLiteral("engine"))
                                                                                    : QVariant(QString()) } };
        break;
    }
    const bool ours = m_lanGet && m_lanGet->room.id == room;
    if (game.isEmpty())
        game = { { QStringLiteral("state"), QStringLiteral("gone") } };
    if (!ours)
        return game;
    // Being downloaded, or what came of it, whatever the room has become: a
    // host that has stopped ends the download itself, and one gone since it
    // failed is said to be gone.
    game.insert(QStringLiteral("title"), m_lanGet->title);
    game.insert(QStringLiteral("host"), m_lanGet->room.host);
    game.insert(QStringLiteral("size"), m_lanGet->size);
    game.insert(QStringLiteral("files"), m_lanGet->files);
    if (m_lanGet->engine) {
        game.insert(QStringLiteral("needs"), m_lanGet->engine->name);
        game.insert(QStringLiteral("needsSize"), m_lanGet->engine->size);
        // Queued behind another engine's, or while the disk is made room on.
        const RecompEngine *engine = recompOf(m_lanGet->engine->id);
        if (engine && engine->waiting)
            game.insert(QStringLiteral("waits"),
                        recompDownloading() ? QStringLiteral("Waiting for %1's download").arg(recompDownloading()->project.name)
                                            : QStringLiteral("Making room on the disk"));
    }
    if (m_lanGet->state != QLatin1String("failed") || game.value(QStringLiteral("state")) != QLatin1String("gone")) {
        game.insert(QStringLiteral("state"), m_lanGet->state);
        game.insert(QStringLiteral("error"), m_lanGet->error);
    }
    return game;
}

QVariantMap ArcadeBackend::lanGameProgress() const {
    if (m_lanGet && m_lanGet->state == QLatin1String("engine")) {
        const QString &id = m_lanGet->engine->id;
        const RecompEngine *engine = recompOf(id);
        return { { QStringLiteral("received"), engine ? engine->installer->running() ? engine->installer->progress() : 0
                                               : id == QLatin1String("retroarch") ? retroarchProgress()
                                                                                  : fbneoProgress() },
                 { QStringLiteral("total"), 100 } };
    }
    return { { QStringLiteral("received"), m_lanFetch->received() }, { QStringLiteral("total"), m_lanFetch->total() } };
}

bool ArcadeBackend::getLanGame(int id) {
    if (running()) {
        m_lastError = QStringLiteral("A game is still running");
        return false;
    }
    // Under way already.
    if (m_lanGet && m_lanGet->room.id == id && m_lanGet->state != QLatin1String("failed"))
        return true;
    // As it is listed: not one whose engine isn't to be had here, or not in
    // its host's version, which couldn't be joined with its files either.
    const bool offered = lanGame(id).value(QStringLiteral("again")).toBool();
    for (const libretro::Room &room : m_lan->rooms()) {
        if (!offered || room.id != id)
            continue;
        // Another's download given up on, if one is under way.
        m_lanFetch->stop();
        m_lanGet = LanGet{ room, QString(), QString(), lanTitle(room), {}, 0, std::nullopt, false, false };
        goOnLanGame();
        return true;
    }
    m_lastError = QStringLiteral("Its host doesn't send it any more");
    return false;
}

void ArcadeBackend::failLanGame(const QString &error) {
    qWarning("[Arcade] %s: %s", qPrintable(m_lanGet->room.game), qPrintable(error));
    m_lanGet->state = QStringLiteral("failed");
    m_lanGet->error = error;
    emit lanGameChanged();
}

bool ArcadeBackend::lanEngineComing() const {
    if (!m_lanGet || !m_lanGet->engine)
        return false;
    const QString &id = m_lanGet->engine->id;
    if (const RecompEngine *engine = recompOf(id))
        return engine->installer->running() || engine->waiting;
    return id == QLatin1String("retroarch") ? m_retroarchInstaller->running() : m_installer->running();
}

void ArcadeBackend::goOnLanGame() {
    const libretro::Room room = m_lanGet->room;
    const QList<lanfiles::File> files = lanGameFiles(room);
    if (!files.isEmpty()) {
        m_lanGet->files = getInfo(files, std::nullopt).value(QStringLiteral("files")).toStringList();
        m_lanGet->size = lanfiles::bytesOf(files);
    }
    if (const std::optional<LanEngine> engine = lanEngineFor(room)) {
        m_lanGet->engine = engine;
        const QString id = engine->id;
        m_lanGet->installing = !lanEngineComing();
        // A recomp engine that is off is turned on, which downloads it where
        // it isn't here: nothing of this game is gone on with meanwhile
        // (onLanEngine(), checkLanGame()).
        if (recompOf(id) && !recompWanted(id)) {
            m_lanGet->state.clear();
            m_lanGet->turnedOn = true;
            setRecompOn(id, true);
        }
        m_lanGet->state = QStringLiteral("engine");
        const bool coming = lanEngineComing();
        qInfo("[Arcade] %s needs %s: it is installed first", qPrintable(room.game), qPrintable(engine->name));
        // Said as it starts (recompChanged(), fbneoChanged()), and as it is
        // over (onLanEngine()).
        if (coming)
            emit lanGameChanged();
        else if (id == QLatin1String("retroarch"))
            downloadRetroArch();
        else if (id == QLatin1String("fbneo"))
            downloadFbneo();
        else if (!engine->off)
            downloadRecomp(id);
        // Not begun: it is being removed; or done already, one that was
        // here and off.
        if (m_lanGet && m_lanGet->state == QLatin1String("engine") && !lanEngineComing())
            onLanEngine();
        return;
    }
    if (files.isEmpty()) {
        m_lanGet->state = QStringLiteral("reading");
        emit lanGameChanged();
        afterRead([this] { checkLanGame(); });
        return;
    }
    m_lanGet->state = QStringLiteral("getting");
    m_lanGetSaid.invalidate();
    const QString address = room.joinAddress.section(QLatin1Char('|'), 0, 0);
    qInfo("[Arcade] %s from its host at %s: %s", qPrintable(room.game), qPrintable(address), qPrintable(getSays(files)));
    m_lanFetch->start(address, m_lan->claimPort(), files, m_gamesFolder, lanGameRoms(room));
    emit lanGameChanged();
}

void ArcadeBackend::onLanEngine() {
    if (!m_lanGet || m_lanGet->state != QLatin1String("engine"))
        return;
    if (lanEngineComing()) {
        emit lanGameChanged();
        return;
    }
    const LanEngine engine = *m_lanGet->engine;
    if (const std::optional<LanEngine> still = lanEngineFor(m_lanGet->room); still && still->id == engine.id) {
        const RecompEngine *recomp = recompOf(engine.id);
        const QString why = recomp ? recomp->message
                            : engine.id == QLatin1String("retroarch") ? m_retroarchMessage : m_fbneoMessage;
        failLanGame(why.isEmpty() ? QStringLiteral("%1 could not be installed: Settings → Arcade → %1").arg(engine.name) : why);
        return;
    }
    // Here now: the folder read with it, its sets checked, then the files.
    m_lanGet->state = QStringLiteral("reading");
    emit lanGameChanged();
    readForLanGame();
}

void ArcadeBackend::readForLanGame() {
    markChanged();
    refresh();
    afterRead([this] { checkLanGame(); });
}

void ArcadeBackend::stopLanGame() {
    m_lanFetch->stop();
    if (!m_lanGet)
        return;
    const LanGet get = *std::exchange(m_lanGet, std::nullopt);
    // An engine being installed goes on, as from its own page; one that
    // hasn't begun, asked for by this alone, doesn't, and is off again.
    if (RecompEngine *engine = get.engine && get.installing && get.state == QLatin1String("engine")
                                   ? recompOf(get.engine->id) : nullptr;
        engine && std::exchange(engine->waiting, false)) {
        if (get.turnedOn)
            setRecompOn(get.engine->id, false);
        else
            emit recompChanged();
    }
    emit lanGameChanged();
}

void ArcadeBackend::onLanFetched(const QString &error) {
    if (!m_lanGet)
        return;
    if (error.isEmpty()) {
        qInfo("[Arcade] %s: downloaded", qPrintable(m_lanGet->room.game));
        m_lanGet->state = QStringLiteral("reading");
        m_lanGet->fetched = true;
        emit lanGameChanged();
    } else {
        failLanGame(error);
    }
    // Whatever came of it, the folder may have a file it hadn't: read again.
    readForLanGame();
}

void ArcadeBackend::checkLanGame() {
    if (!m_lanGet || m_lanGet->state != QLatin1String("reading") || m_reading || m_dirty)
        return;
    const libretro::Room &room = m_lanGet->room;
    // Another engine still to be had (FinalBurn Neo's core, once RetroArch
    // is here).
    if (const std::optional<LanEngine> engine = lanEngineFor(room);
        engine && !(m_lanGet->engine && m_lanGet->engine->id == engine->id)) {
        goOnLanGame();
        return;
    }
    QString why;
    if (room.engine.isEmpty()) {
        why = netplayRefusal(room.game, libretro::coreNamed(room.core).value_or(libretro::Core::FbNeo), false);
    } else if (const RecompEngine *engine = recompOf(room.engine)) {
        // Its set check first, which says so (recompChanged()).
        if (engine->checking || engine->checkAgain)
            return;
        if (recompSetOf(*engine, room.rom, room.game).isEmpty()) {
            const recomp::Verdict *verdict = recompVerdict(room.engine, room.game);
            why = verdict && !verdict->problem.isEmpty()
                      ? QStringLiteral("%1 doesn't play it: %2").arg(engine->project.name, verdict->problem)
                      : QStringLiteral("%1 doesn't play it").arg(engine->project.name);
        }
    }
    if (!why.isEmpty() && !m_lanGet->fetched && !lanGameFiles(room).isEmpty()) {
        // Its engine is here, and says what it lacks.
        goOnLanGame();
        return;
    }
    if (why.isEmpty()) {
        m_lanGet.reset();
        emit lanGameChanged();
    } else {
        failLanGame(why);
    }
    // Its room, of a game of the folder now.
    emit lanRoomsChanged();
    showLanRooms();
}

QVariantMap ArcadeBackend::recompRoom(int id, bool lan) const {
    for (const QVariant &value : lan ? lanRooms() : rooms()) {
        const QVariantMap room = value.toMap();
        if (room.value(QStringLiteral("id")).toInt() == id && room.contains(QStringLiteral("watch")))
            return room.value(QStringLiteral("info")).toMap();
    }
    return {};
}

QVariantMap ArcadeBackend::roomInfo(const libretro::Room &room, const QDateTime &now, bool ready,
                                    const QString &yourCore, const QString &yourRetroArch) const {
    // FinalBurn Neo's, OSD/OS's LAN core's, hosted on the local network
    // (libretro::lanCorePath()), or TAD reComp's.
    const std::optional<libretro::Core> core = libretro::coreNamed(room.core);
    const bool tad = core == libretro::Core::Tad;
    const bool fbneo = core.has_value();
    const bool have = fbneo && !room.game.isEmpty() && (tad ? tadHas(room.game) : fbneoHas(room.game));
    // A game of the folder by its name there; any other as its host has it.
    const QString title = have ? titleOf(room.game) : room.rom.isEmpty() ? QStringLiteral("?") : room.rom;
    // Why it can't be joined from here, as rooms() leaves it out: the room's
    // own reasons, then its game's, as the lists and starting it have them
    // (netplayRefusal()). A password is none: it is typed as the room is
    // joined.
    QString why;
    if (!fbneo)
        why = QStringLiteral("OSD/OS joins FinalBurn Neo's and TAD reComp's games alone: this one is %1's")
                  .arg(room.core.isEmpty() ? QStringLiteral("another core") : room.core);
    else if (!room.connectable)
        why = QStringLiteral("Its host's connection takes no players");
    else if (!room.joinable)
        why = room.game.isEmpty() ? QStringLiteral("Its game isn't named as a set")
              : room.insideAddress ? QStringLiteral("The lobby gives an address inside a network, not on the internet")
              : room.joinAddress.isEmpty() ? QStringLiteral("The lobby gives no address it can be joined at")
                                           : QStringLiteral("Its host's RetroArch can't be joined from here");
    else if (!ready)
        why = noCoreReason(*core);
    else
        why = netplayRefusal(room.game, *core, false);
    return { { QStringLiteral("id"), room.id }, { QStringLiteral("title"), title }, { QStringLiteral("rom"), room.rom },
             { QStringLiteral("set"), have ? room.game : QString() }, { QStringLiteral("crc"), room.crc },
             { QStringLiteral("core"), room.core }, { QStringLiteral("coreVersion"), room.coreVersion },
             { QStringLiteral("subsystem"), room.subsystem }, { QStringLiteral("retroarch"), room.retroarch },
             { QStringLiteral("frontend"), room.frontend }, { QStringLiteral("host"), room.host },
             { QStringLiteral("country"), room.country }, { QStringLiteral("relay"), room.relay },
             { QStringLiteral("players"), room.players }, { QStringLiteral("spectators"), room.spectators },
             { QStringLiteral("minutes"), room.created.isValid() ? std::max<qint64>(0, room.created.secsTo(now) / 60) : -1 },
             { QStringLiteral("password"), room.password }, { QStringLiteral("spectatePassword"), room.spectatePassword },
             { QStringLiteral("connectable"), room.connectable }, { QStringLiteral("joinable"), why.isEmpty() },
             { QStringLiteral("why"), why },
             { QStringLiteral("coreMatch"), !fbneo ? QString() : coreMatch(room.coreVersion, yourCore) },
             { QStringLiteral("retroarchMatch"), retroarchMatch(room.retroarch, yourRetroArch) } };
}

QVariantMap ArcadeBackend::lobby() const {
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool ready = fbneoReady();
    const bool tadHere = tadReady();
    // Ours, while its file is here, and whether it is read, still being
    // read, couldn't be, or isn't installed.
    const bool retroarchHere = !retroarchPath().isEmpty();
    const bool coreHere = !libretro::corePath(m_dataRoot).isEmpty();
    const QString yourRetroArch = retroarchHere ? m_retroarchVersion : QString();
    const QString yourCore = coreHere ? m_coreVersion : QString();
    const auto versionState = [](bool here, const QString &version, bool reading) {
        return !here ? QStringLiteral("missing") : !version.isEmpty() ? QStringLiteral("read")
               : reading ? QStringLiteral("reading") : QStringLiteral("failed");
    };
    struct Listed {
        bool fbneo;
        QString core;
        QString title;
        int id;
        QVariantMap entry;
    };
    QList<Listed> listed;
    for (const libretro::Room &room : m_lobby) {
        // What is said of it (roomInfo()), under its title: a game of the
        // folder by its name there; any other as its host has it.
        const bool tad = libretro::coreNamed(room.core) == libretro::Core::Tad;
        QVariantMap entry = roomInfo(room, now, tad ? tadHere : ready, tad ? m_tadCoreVersion : yourCore, yourRetroArch);
        listed.append({ room.core == QLatin1String("FinalBurn Neo"), room.core,
                        entry.value(QStringLiteral("title")).toString(), room.id, std::move(entry) });
    }
    // FinalBurn Neo's first, then by core and title, the newest first.
    std::sort(listed.begin(), listed.end(), [](const Listed &a, const Listed &b) {
        if (a.fbneo != b.fbneo)
            return a.fbneo;
        if (const int core = a.core.compare(b.core, Qt::CaseInsensitive))
            return core < 0;
        if (const int title = a.title.compare(b.title, Qt::CaseInsensitive))
            return title < 0;
        return a.id > b.id;
    });
    QVariantList rooms;
    for (const Listed &room : std::as_const(listed))
        rooms << room.entry;
    return { { QStringLiteral("state"), !m_roomsRead ? QStringLiteral("loading")
                                        : m_roomsProblem.isEmpty() ? QStringLiteral("ready") : QStringLiteral("failed") },
             { QStringLiteral("problem"), m_roomsProblem },
             { QStringLiteral("rooms"), rooms },
             { QStringLiteral("yourCore"), yourCore },
             { QStringLiteral("yourCoreState"), versionState(coreHere, yourCore, !m_coreInfoRead.isNull()) },
             { QStringLiteral("yourRetroArch"), yourRetroArch },
             { QStringLiteral("yourRetroArchState"), versionState(retroarchHere, yourRetroArch, !m_versionRead.isNull()) } };
}

void ArcadeBackend::refreshRooms() {
    if (!m_onlinePlay)
        return;
    // Ours too, which the rooms are matched against.
    readOwnVersions();
    // Each installed recomp engine's lobby, in the same refresh: nothing of
    // their services is asked with Online Play off.
    for (const auto &engine : m_recomps)
        readRecompLobby(*engine);
    if (m_lobbyReply)
        return;
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    m_lobbyReply = m_nam->get(requestFor(m_lobbyUrl, kLobbyTimeoutMs));
    // A list of rooms is tens of kilobytes.
    limitReply(m_lobbyReply, kLobbyMaxBytes);
    connect(m_lobbyReply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = std::exchange(m_lobbyReply, nullptr);
        reply->deleteLater();
        const bool first = !std::exchange(m_roomsRead, true);
        // What the Online Games folder and filter show of a room.
        const auto shown = [](const QList<libretro::Room> &rooms) {
            QStringList keys;
            for (const libretro::Room &room : rooms)
                keys << QString::number(room.id) + room.game + room.host + room.country + (room.asksPassword() ? "p" : "");
            return keys;
        };
        const QStringList before = shown(m_rooms);
        const QString problemBefore = m_roomsProblem;
        const bool big = tooBig(reply, kLobbyMaxBytes);
        if (reply->error() == QNetworkReply::NoError && !big) {
            m_lobby = libretro::readWholeLobby(reply->readAll());
            m_rooms.clear();
            for (const libretro::Room &room : std::as_const(m_lobby)) {
                if (room.joinable)
                    m_rooms << room;
            }
            m_roomsProblem.clear();
        } else {
            m_rooms.clear();
            m_lobby.clear();
            m_roomsProblem = QStringLiteral("RetroArch's lobby can't be reached: ")
                             + (big ? QStringLiteral("its answer is too big") : reply->errorString());
            qWarning("[Arcade] %s", qPrintable(m_roomsProblem));
        }
        emit roomsChanged();
        // The Online Games folder, and the Arcade screen's filter: read again
        // only for rooms that came or went, not at every read of a lobby as
        // it was (one every twenty seconds while it is shown), which would
        // have the screen's filters made again each time. The folder is
        // told of the first read whatever it found: asked for before it, it
        // waits to be listed (requestEntries()), with no room in the lobby
        // too.
        const bool changed = shown(m_rooms) != before || m_roomsProblem != problemBefore;
        if (first || changed)
            emit entriesReady(QStringLiteral("online"));
        if (changed)
            emit gamesChanged();
    });
}

void ArcadeBackend::readRecompLobby(RecompEngine &engine) {
    const recomp::Project &project = engine.project;
    // Only an engine that is here and on, which joins what its lobby lists; once
    // at a time.
    if (!recompOn(project.id) || !recompnet::playsOnline(project)) {
        forgetRecompLobby(engine);
        return;
    }
    if (engine.lobbyReply)
        return;
    // Its lobby asked for the matches of the protocol its release speaks,
    // and nothing else: no name, no account, no cookie kept or sent.
    const QUrl url = recompnet::lobbyUrl(engine.service, project.onlineProtocol);
    if (url.isEmpty())
        return;
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    QNetworkRequest request = requestFor(url, kLobbyTimeoutMs);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    QNetworkReply *reply = m_nam->get(request);
    engine.lobbyReply = reply;
    // A list of 200 matches at most is tens of kilobytes.
    limitReply(reply, kRecompLobbyMaxBytes);
    connect(reply, &QNetworkReply::finished, this, [this, id = project.id, reply] {
        RecompEngine *e = recompOf(id);
        if (!e || e->lobbyReply != reply) {
            reply->deleteLater();
            return;
        }
        e->lobbyReply = nullptr;
        takeRecompLobby(*e, reply);
    });
}

void ArcadeBackend::takeRecompLobby(RecompEngine &engine, QNetworkReply *reply) {
    reply->deleteLater();
    const bool first = !std::exchange(engine.lobbyRead, true);
    // What Online Games shows of a match.
    const auto shown = [](const QList<recompnet::Match> &matches) {
        QStringList keys;
        for (const recompnet::Match &match : matches)
            keys << match.code + match.game + match.name + match.version + (match.watching ? "w" : "");
        return keys;
    };
    const QStringList before = shown(engine.matches);
    const QString problemBefore = engine.lobbyProblem;
    const bool big = tooBig(reply, kRecompLobbyMaxBytes);
    QString why;
    if (reply->error() == QNetworkReply::NoError && !big) {
        engine.matches = recompnet::readLobby(reply->readAll(), &why);
    } else {
        engine.matches.clear();
        why = big ? QStringLiteral("its answer is too big") : reply->errorString();
    }
    engine.lobbyProblem = why.isEmpty() ? QString()
                                        : QStringLiteral("%1's lobby can't be read: %2").arg(engine.project.name, why);
    if (!engine.lobbyProblem.isEmpty() && engine.lobbyProblem != problemBefore)
        qWarning("[Arcade] %s", qPrintable(engine.lobbyProblem));
    // Each match's id, the one it had while it was listed.
    QHash<QString, int> ids;
    for (const recompnet::Match &match : std::as_const(engine.matches)) {
        int id = engine.matchIds.value(match.code);
        if (id == 0)
            id = m_recompNextRoom++;
        ids.insert(match.code, id);
    }
    engine.matchIds = std::move(ids);
    emit roomsChanged();
    // As RetroArch's lobby's read: the folder and the filter listed again for
    // matches that came or went, the folder told of the first read.
    const bool changed = shown(engine.matches) != before || engine.lobbyProblem != problemBefore;
    if (first || changed)
        emit entriesReady(QStringLiteral("online"));
    if (changed)
        emit gamesChanged();
}

void ArcadeBackend::forgetRecompLobby(RecompEngine &engine) {
    if (QNetworkReply *reply = std::exchange(engine.lobbyReply, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    engine.matches.clear();
    engine.matchIds.clear();
    engine.lobbyProblem.clear();
    engine.lobbyRead = false;
}

QStringList ArcadeBackend::codeEngines() const {
    QStringList names;
    if (!m_onlinePlay)
        return names;
    for (const auto &engine : m_recomps) {
        if (recompOn(engine->project.id) && recompnet::joinsByCode(engine->project))
            names << engine->project.name;
    }
    return names;
}

std::optional<QVariantMap> ArcadeBackend::codeRow() const {
    const QStringList engines = codeEngines();
    if (engines.isEmpty())
        return std::nullopt;
    const QVariantMap info{ { QStringLiteral("kind"), QStringLiteral("code") },
                            { QStringLiteral("id"), kJoinByCodeRoom },
                            { QStringLiteral("engines"), engines } };
    return QVariantMap{ { QStringLiteral("id"), kJoinByCodeRoom }, { QStringLiteral("set"), QString() },
                        { QStringLiteral("title"), QStringLiteral("Join by Code") },
                        { QStringLiteral("joinCode"), true }, { QStringLiteral("info"), info } };
}

QVariantMap ArcadeBackend::lookUpCode(const QString &typed) {
    dropCodeLookup();
    const auto refused = [](const QString &title, const QString &message) {
        return QVariantMap{ { QStringLiteral("state"), QStringLiteral("error") }, { QStringLiteral("title"), title },
                            { QStringLiteral("message"), message } };
    };
    if (!m_onlinePlay)
        return refused(QStringLiteral("Online Play Is Off"),
                       QStringLiteral("A code is looked up online: turn on Settings → Arcade → Online Play"));
    // The engines whose services are asked: those on here whose service has
    // the route; and every project that has one, for the message where none
    // is on.
    QList<RecompEngine *> asked;
    QStringList could;
    for (const auto &engine : m_recomps) {
        if (!recompnet::joinsByCode(engine->project))
            continue;
        could << engine->project.name;
        if (recompOn(engine->project.id))
            asked << engine.get();
    }
    if (asked.isEmpty()) {
        QString which = could.isEmpty() ? QStringLiteral("a recomp engine") : could.constLast();
        if (could.size() > 1)
            which = could.mid(0, could.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" or ") + which;
        return refused(QStringLiteral("No Engine Joins by Code"),
                       QStringLiteral("Turn on %1 in Settings → Arcade to join a match by its code").arg(which));
    }
    const QString code = recompnet::typedCode(typed);
    if (code.isEmpty())
        return refused(QStringLiteral("Not a Code"),
                       QStringLiteral("A code is 6 letters and digits, as K7Q-M2X: no 0, 1, I, L or O"));
    m_codeLookup.code = code;
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    for (RecompEngine *engine : std::as_const(asked)) {
        const QUrl url = recompnet::codeUrl(engine->service, code);
        if (url.isEmpty()) {
            m_codeLookup.unreached << QStringLiteral("%1's service has no address").arg(engine->project.name);
            continue;
        }
        // As its lobby is read: the code and nothing else, no name, no
        // account, no cookie kept or sent; a match's answer is a few lines.
        QNetworkRequest request = requestFor(url, kLobbyTimeoutMs);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        QNetworkReply *reply = m_nam->get(request);
        limitReply(reply, kRecompLobbyMaxBytes);
        m_codeLookup.replies.insert(engine->project.id, reply);
        connect(reply, &QNetworkReply::finished, this,
                [this, id = engine->project.id, reply] { takeCodeAnswer(id, reply); });
    }
    if (m_codeLookup.replies.isEmpty()) {
        QVariantMap verdict = codeVerdict();
        m_codeLookup = {};
        return verdict;
    }
    return { { QStringLiteral("state"), QStringLiteral("looking") }, { QStringLiteral("code"), code } };
}

void ArcadeBackend::takeCodeAnswer(const QString &id, QNetworkReply *reply) {
    reply->deleteLater();
    // An answer to a lookup since dropped goes nowhere.
    if (m_codeLookup.replies.value(id) != reply)
        return;
    m_codeLookup.replies.remove(id);
    const RecompEngine *engine = recompOf(id);
    const QString name = engine ? engine->project.name : id;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const bool big = tooBig(reply, kRecompLobbyMaxBytes);
    const QByteArray body = big ? QByteArray() : reply->readAll();
    const auto refuse = [this](const QString &kind, const QString &title, const QString &message) {
        m_codeLookup.refusals << QVariantMap{ { QStringLiteral("kind"), kind }, { QStringLiteral("title"), title },
                                              { QStringLiteral("message"), message } };
    };
    QString why;
    const std::optional<recompnet::CodeMatch> match =
        !engine || big || status != 200 ? std::nullopt : recompnet::readCodeAnswer(body, &why);
    if (!engine) {
        m_codeLookup.unreached << QStringLiteral("%1 is no longer here").arg(name);
    } else if (big) {
        m_codeLookup.unreached << QStringLiteral("%1's service sent more than a match's answer").arg(name);
    } else if (status == 404) {
        m_codeLookup.unknown << name;
    } else if (status == 409 || status == 410) {
        // The service's own words: full, or under way already.
        const QString said = recompnet::serviceError(body);
        refuse(QStringLiteral("service"), QStringLiteral("Match Can't Be Joined"),
               said.isEmpty() ? QStringLiteral("%1's service won't let anyone join that match now").arg(name) : said);
    } else if (status != 200) {
        const QString said = recompnet::serviceError(body);
        m_codeLookup.unreached << QStringLiteral("%1's service %2")
                                      .arg(name, !said.isEmpty() ? QStringLiteral("said: ") + said
                                                 : status > 0    ? QStringLiteral("answered %1").arg(status)
                                                                 : QStringLiteral("can't be reached: ") + reply->errorString());
    } else if (!match) {
        m_codeLookup.unreached << QStringLiteral("%1's service: %2").arg(name, why);
    } else {
        // A match its program can join from here: the protocol the release
        // installed speaks and its version, as a listed match's
        // (recompMatchRow()); a game of the folder whose set passed the
        // engine's check.
        const QString yours = recompOnlineVersion(*engine);
        const QString set = recompSetOf(*engine, match->game);
        const recomp::Project &project = engine->project;
        if (match->protocol != project.onlineProtocol || bareVersion(match->version) != bareVersion(yours)) {
            refuse(QStringLiteral("version"), QStringLiteral("Another Version"),
                   bareVersion(match->version) != bareVersion(yours) || match->version.isEmpty()
                       ? QStringLiteral("The match is on %1 %2, and you have %3: the two can't play together")
                             .arg(name, match->version.isEmpty() ? QStringLiteral("?") : match->version, yours)
                       : QStringLiteral("The match's %1 %2 speaks protocol %3, and yours %4: the two can't play together")
                             .arg(name, match->version).arg(match->protocol).arg(project.onlineProtocol));
        } else if (set.isEmpty()) {
            refuse(QStringLiteral("game"), QStringLiteral("Game Not in Your Library"),
                   QStringLiteral("The match is of %1, which isn't in your games folder or hasn't passed "
                                  "%2's set check")
                       .arg(match->title, name));
        } else {
            const recomp::Game *game = recompCatalog(project.id).gameOf(set);
            m_codeLookup.found << QVariantMap{ { QStringLiteral("engine"), project.id },
                                               { QStringLiteral("core"), name },
                                               { QStringLiteral("title"), titleOf(set) },
                                               { QStringLiteral("set"), set },
                                               { QStringLiteral("version"), match->version },
                                               { QStringLiteral("players"), game ? game->players : match->players } };
        }
    }
    if (!m_codeLookup.replies.isEmpty())
        return;
    const QVariantMap verdict = codeVerdict();
    if (verdict.value(QStringLiteral("state")).toString() != QLatin1String("found"))
        qInfo("[Arcade] Code %s: %s", qPrintable(m_codeLookup.code),
              qPrintable(verdict.value(QStringLiteral("message")).toString()));
    emit codeLookedUp(verdict);
}

QVariantMap ArcadeBackend::codeVerdict() const {
    const CodeLookup &l = m_codeLookup;
    const QString spaced = recompnet::spacedCode(l.code);
    if (!l.found.isEmpty()) {
        // In the engines' order, whichever service answered first.
        QVariantList matches;
        for (const auto &engine : m_recomps) {
            for (const QVariant &found : l.found) {
                if (found.toMap().value(QStringLiteral("engine")).toString() == engine->project.id)
                    matches << found;
            }
        }
        return { { QStringLiteral("state"), QStringLiteral("found") }, { QStringLiteral("code"), l.code },
                 { QStringLiteral("matches"), matches } };
    }
    const auto said = [&l](const QString &title, const QString &message) {
        return QVariantMap{ { QStringLiteral("state"), QStringLiteral("error") }, { QStringLiteral("code"), l.code },
                            { QStringLiteral("title"), title }, { QStringLiteral("message"), message } };
    };
    // A match that can't be joined from here first, by what stands in the
    // way: its version, its game, then its service's word.
    for (const QString &kind : { QStringLiteral("version"), QStringLiteral("game"), QStringLiteral("service") }) {
        for (const QVariantMap &refusal : l.refusals) {
            if (refusal.value(QStringLiteral("kind")).toString() == kind)
                return said(refusal.value(QStringLiteral("title")).toString(),
                            refusal.value(QStringLiteral("message")).toString());
        }
    }
    // Then no match with the code, where a service said so; the services
    // that couldn't be asked said too.
    if (!l.unknown.isEmpty()) {
        QString message =
            QStringLiteral("No match has the code %1. A code lasts 30 minutes: ask the host for the one their game "
                           "shows now")
                .arg(spaced);
        if (!l.unreached.isEmpty())
            message += QStringLiteral("\n") + l.unreached.join(QLatin1Char('\n'));
        return said(QStringLiteral("No Match With That Code"), message);
    }
    return said(QStringLiteral("Service Not Reachable"), l.unreached.join(QLatin1Char('\n')));
}

void ArcadeBackend::cancelCodeLookup() {
    dropCodeLookup();
}

void ArcadeBackend::dropCodeLookup() {
    const QHash<QString, QNetworkReply *> replies = std::exchange(m_codeLookup.replies, {});
    for (QNetworkReply *reply : replies) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    m_codeLookup = {};
}

bool ArcadeBackend::joinCode(const QString &engineId, const QString &code) {
    m_lastError.clear();
    const QString wanted = recompnet::typedCode(code);
    const RecompEngine *engine = recompOf(engineId);
    if (!m_onlinePlay) {
        m_lastError = QStringLiteral("Online Play is off: Settings → Arcade → Online Play");
        return false;
    }
    // A match the last lookup found, of this engine, as it found it.
    if (engine && !wanted.isEmpty() && wanted == m_codeLookup.code && m_codeLookup.replies.isEmpty()) {
        for (const QVariant &value : std::as_const(m_codeLookup.found)) {
            const QVariantMap found = value.toMap();
            if (found.value(QStringLiteral("engine")).toString() != engineId)
                continue;
            // Its set as it was: still in the folder, its check passed.
            const QString set = found.value(QStringLiteral("set")).toString();
            const recomp::Game *game = recompCatalog(engineId).gameOf(set);
            if (!game || !recompOn(engineId) || !recompnet::joinsByCode(engine->project)
                || recompSetOf(*engine, game->id, set) != set)
                break;
            recompnet::Play play;
            play.way = recompnet::Way::Join;
            play.code = wanted;
            return joinRecomp(*engine, set, play);
        }
    }
    m_lastError = QStringLiteral("No match with the code %1 was found to join").arg(recompnet::spacedCode(wanted));
    return false;
}

void ArcadeBackend::downloadGenres() {
    // One put in either folder since is what the genres are read from.
    if (m_genresReply || !m_genresUrl.isValid() || m_genresAgain->isActive() || !m_genresFrom.isEmpty() || m_sets.isEmpty())
        return;
    // Not beside a game, which the folder read again would hold up.
    if (running()) {
        m_genresAgain->start(m_genresAgainMs);
        return;
    }
    if (!m_nam)
        m_nam = new QNetworkAccessManager(this);
    qInfo("[Arcade] No catver.ini for the games' genres: downloading progettosnaps' into %s", qPrintable(m_home));
    m_genresReply = m_nam->get(requestFor(m_genresUrl, kGenresTimeoutMs));
    limitReply(m_genresReply, kGenresMaxBytes);
    connect(m_genresReply, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = std::exchange(m_genresReply, nullptr);
        reply->deleteLater();
        const bool big = tooBig(reply, kGenresMaxBytes);
        const bool failed = reply->error() != QNetworkReply::NoError;
        const QByteArray data = !failed && !big ? reply->readAll() : QByteArray();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // No answer, or one cut short.
        if (failed && !big && (status == 0 || status == 200)) {
            qWarning("[Arcade] catver.ini couldn't be downloaded (%s): tried again in %d s", qPrintable(reply->errorString()),
                     m_genresAgainMs / 1000);
            m_genresMessage = QStringLiteral("The list of genres could not be downloaded: check the network"
                                             " • It is tried again by itself in a while");
            m_genresAgain->start(m_genresAgainMs);
            m_genresAgainMs = std::min(m_genresAgainMs * 2, kRaiseRetryMostMs);
            return;
        }
        // catver.ini by its section of genres, else not taken.
        if (!data.contains("[Category]")) {
            qWarning("[Arcade] catver.ini couldn't be downloaded (%s): no genres for now",
                     qPrintable(big ? QStringLiteral("too big") : failed ? reply->errorString()
                                                                        : QStringLiteral("another file in its place")));
            m_genresMessage = QStringLiteral("The list of genres could not be downloaded: %1 did not give it"
                                             " • It is tried again by itself in an hour").arg(m_genresUrl.host());
            m_genresAgain->start(kGenresRetrySeconds * 1000);
            return;
        }
        // Megabytes, written to the card off the GUI thread (as the pictures
        // are), then read with the folder, now that it is there.
        const QString home = m_home;
        QtConcurrent::run(&m_pictureSaves, [home, data] {
            return QDir().mkpath(home) && writeFileAtomically(home + QStringLiteral("/catver.ini"), data);
        }).then(this, [this](bool written) {
            if (!written) {
                qWarning("[Arcade] catver.ini couldn't be written: no genres for now");
                m_genresMessage = QStringLiteral("The list of genres could not be saved: the disk may be full");
                m_genresAgain->start(kGenresRetrySeconds * 1000);
                return;
            }
            m_genresMessage.clear();
            readAgain();
        });
    });
}

void ArcadeBackend::raiseOwnDownloads() {
    // The floor rose with an update, and OSD/OS's own downloads rise with it;
    // a program installed otherwise is the system's or the user's. Not beside
    // a game, which may be playing in one, or about to (running(): a LAN
    // join waiting for its ports, a recomp game for its set's copy), nor
    // under a video (setScreenTaken()).
    if (running() || m_screenTaken)
        return;
    const auto older = [](const QString &have, const QString &want) {
        const QVersionNumber version = QVersionNumber::fromString(have.section(QLatin1Char(' '), 0, 0));
        return !version.isNull() && version < QVersionNumber::fromString(want);
    };
    const auto due = [](const Raise &raise, const ProgramInstaller *installer) {
        return !raise.done && !raise.waits && raise.failures < kRecompRaiseTries && !installer->running();
    };
    const ProgramInstaller::Source retroarch = ProgramInstaller::retroarch(m_dataRoot);
    if (due(m_retroarchRaise, m_retroarchInstaller) && retroarch.available && !m_retroarchVersion.isEmpty()
        && retroarchPath() == libretro::downloadedRetroArch(m_dataRoot) && older(m_retroarchVersion, retroarch.version)) {
        qInfo("[Arcade] RetroArch %s downloaded before: %s in its place, as every machine plays with",
              qPrintable(m_retroarchVersion), qPrintable(retroarch.version));
        m_retroarchRaise.raising = true;
        downloadRetroArch();
        m_retroarchRaise.raising = m_retroarchInstaller->running();
    }
    // MAME's version as the MAME there said it (games.json's of another,
    // replaced since, is not this one's).
    const ProgramInstaller::Source mame = mameSource(m_dataRoot, m_mameArchive, m_mameArchiveSha256);
    if (due(m_mameRaise, m_mameInstaller) && mame.available && !m_build.isEmpty()
        && (mamePath() == mame::downloadedMame(m_dataRoot) || !m_mameArchive.isEmpty())
        && m_identity == mameIdentity() && older(m_build, mame.version)) {
        qInfo("[Arcade] MAME %s downloaded before: %s in its place, as every machine plays with",
              qPrintable(m_build), qPrintable(mame.version));
        m_mameRaise.raising = true;
        downloadMame();
        m_mameRaise.raising = m_mameInstaller->running();
    }
}

bool ArcadeBackend::raiseGivenUp(int &failures, const ProgramInstaller &installer) {
    const ProgramInstaller::Failure failure = installer.failure();
    if (failure == ProgramInstaller::Failure::Lasting)
        failures = kRecompRaiseTries;
    else if (failure == ProgramInstaller::Failure::CutShort)
        ++failures;
    if (failures >= kRecompRaiseTries)
        return true;
    if (!m_raiseRetry->isActive()) {
        m_raiseRetry->start(m_raiseRetryMs);
        m_raiseRetryMs = std::min(m_raiseRetryMs * 2, kRaiseRetryMostMs);
    }
    return false;
}

QString ArcadeBackend::raiseEnded(Raise &raise, bool ok, const ProgramInstaller &installer, const QString &name,
                                  const QString &version, const QString &message) {
    const bool raising = std::exchange(raise.raising, false);
    raise.done = raise.done || (raising && ok);
    if (!raising || ok)
        return message;
    qWarning("[Arcade] %s not raised to %s: %s", qPrintable(name), qPrintable(version), qPrintable(message));
    const QString why = QStringLiteral("Not updated to %1: %2").arg(version, message);
    raise.waits = !raiseGivenUp(raise.failures, installer);
    return raise.waits ? why + QStringLiteral(" • It is tried again by itself in a while") : why;
}

bool ArcadeBackend::makeRecompRoom() {
    if (m_packing)
        return true;
    // Whole programs of a version before (0.0.60's kept none packed), or of
    // a disk that had more room then.
    if (m_packFailed || running() || !recomp::packs(recompSystem()))
        return false;
    const qint64 free = ProgramInstaller::freeSpace(m_dataRoot);
    if (free < 0 || free >= ProgramInstaller::kRoomyBytes)
        return false;
    QStringList whole;
    for (const auto &engine : m_recomps) {
        const QString &id = engine->project.id;
        if (recompInstalled(id) && !programs().recompPackaged.contains(id) && !engine->installer->running()
            && !engine->removing)
            whole << recomp::unpackedPrograms(recompFolder(*engine), engine->project.launcher);
    }
    if (whole.isEmpty())
        return false;
    qInfo("[Arcade] The disk is short (%lld MB free): the recomp engines' %d programs are packed",
          static_cast<long long>(free / 1000000), int(whole.size()));
    m_packing = std::make_shared<background::Pace>();
    m_packing->setResting(true);
    m_packing->setHalted(m_screenTaken);
    m_packed = QtConcurrent::run(background::pool(), [whole, pace = m_packing] {
        background::quiet();
        QString why;
        for (const QString &program : whole) {
            if (!pace->go() || !why.isEmpty())
                break;
            why = recomp::packProgram(program, [&pace] { return pace->go(); });
        }
        // (one stopped is no failure)
        return pace->go() ? why : QString();
    });
    whenDone(m_packed, [this](const QString &why) {
        m_packing.reset();
        if (!why.isEmpty()) {
            m_packFailed = true;
            qWarning("[Arcade] The recomp engines' programs stay whole: %s", qPrintable(why));
        }
        // The download asked for starts, and says so if there is too little
        // room.
        startWaitingRecomp();
        raiseRecomps();
    });
    emit recompChanged();
    return true;
}

void ArcadeBackend::raiseRecomps() {
    // An update raised the versions this OSD/OS plays with; what it
    // downloaded before rises with them. Not beside a game, which may be
    // playing in one, or about to (running()): once it has ended. An engine
    // risen is of the version pinned, and asked no more; one whose download
    // failed, or couldn't start (a game of its own playing), at the next
    // chance: the image starts the network only once the app is up, so a
    // cold boot's first try fails.
    // Nor under a video (setScreenTaken()).
    if (running() || m_screenTaken || !m_appCore || !m_appCore->is_module_enabled(kModuleId))
        return;
    // Those this OSD/OS brings, turned on beside the user's own.
    takeNewRecomps();
    // Where the disk is short, room first: it comes back here.
    if (makeRecompRoom())
        return;
    for (const auto &engine : m_recomps) {
        const recomp::Project &project = engine->project;
        const bool here = recompInstalled(project.id);
        if (engine->raising || engine->raiseFailures >= kRecompRaiseTries || engine->installer->running()
            || engine->waiting || engine->removing || (!here && !recompWanted(project.id))
            || programs().recompPackaged.contains(project.id) || !recompDownloadable(*engine))
            continue;
        const QString have = here ? recomp::installedVersion(project, recompFolder(*engine), recompSystem()) : QString();
        if (here && !recomp::olderVersion(have, project.version))
            continue;
        if (here)
            qInfo("[Arcade] %s %s downloaded before: %s in its place, as this OSD/OS plays with",
                  qPrintable(project.name), qPrintable(have), qPrintable(project.version));
        else
            qInfo("[Arcade] %s is on, and not here yet: %s downloaded", qPrintable(project.name),
                  qPrintable(project.version));
        engine->raising = true;
        downloadRecomp(project.id);
        if (!engine->installer->running() && !engine->waiting)
            engine->raising = false;
    }
}

void ArcadeBackend::setScreenTaken(bool taken) {
    if (!taken) {
        // After a moment: the next video of a list, or the menus drawn.
        if (m_screenTaken && !m_screenFree->isActive())
            m_screenFree->start();
        return;
    }
    m_screenFree->stop();
    if (!m_screenTaken)
        followScreen(true);
}

void ArcadeBackend::setScreenFreeDelay(int ms) {
    m_screenFree->setInterval(ms);
}

void ArcadeBackend::followScreen(bool taken) {
    m_screenTaken = taken;
    m_retroarchInstaller->setScreenTaken(taken);
    m_mameInstaller->setScreenTaken(taken);
    for (const auto &engine : m_recomps)
        engine->installer->setScreenTaken(taken);
    if (m_packing)
        m_packing->setHalted(taken);
    if (!taken) {
        raiseRecomps();
        raiseOwnDownloads();
    }
    emit recompChanged();
}

void ArcadeBackend::takeNewRecomps() {
    if (std::exchange(m_recompsTaken, true) || !m_appCore)
        return;
    // The engines this machine has been offered before, by their ids: those
    // new since came with an update. The first time all of them are known,
    // whichever are here.
    const QVariant saved = m_appCore->get_setting(kModuleId, QStringLiteral("recomp_known"));
    const bool first = !saved.isValid() || saved.isNull();
    const QStringList before = saved.toStringList();
    const bool plays = std::any_of(m_recomps.cbegin(), m_recomps.cend(), [this](const auto &engine) {
        return recompOn(engine->project.id) && !programs().recompPackaged.contains(engine->project.id);
    });
    QStringList known = before;
    QStringList fresh;
    for (const auto &engine : m_recomps) {
        const QString &id = engine->project.id;
        if (known.contains(id) || !recompOffered(*engine))
            continue;
        known << id;
        // Not one a package brings, which is here and on; nor one turned
        // on or off already.
        if (!first && plays && recompDownloadable(*engine) && !recompInstalled(id) && !m_recompOn.contains(id))
            fresh << id;
    }
    if (known != before)
        m_appCore->save_setting(kModuleId, QStringLiteral("recomp_known"), known);
    for (const QString &id : std::as_const(fresh)) {
        qInfo("[Arcade] %s is new in this OSD/OS: turned on beside the engines here", qPrintable(engineName(id)));
        setRecompOn(id, true);
    }
}

void ArcadeBackend::readOwnVersions() {
    // A file is done with once its read has ended, or been stopped before it
    // said its version twice (slow): asked again, a core loads faster from
    // the cache.
    const auto doneWith = [this](const QString &stamp, bool slow) {
        if (slow && !m_slowVersions.contains(stamp)) {
            m_slowVersions.insert(stamp);
            return false;
        }
        return true;
    };
    // What a run before read of a file of the same stamp, kept in the
    // arcade folder (EngineVersions.h): taken as it is, nothing asked. Each
    // ask a process started on the app's behalf, a core loaded by a copy of
    // the app, every run with online play on: a second and more on a Pi.
    const QString kept = engineversions::file(m_home);
    bool taken = false;
    const QString program = retroarchPath();
    const QString programStamp = program.isEmpty() ? QString() : fileStamp(QFileInfo(program));
    if (programStamp != m_retroarchVersionOf && !m_versionRead) {
        if (program.isEmpty()) {
            m_retroarchVersion.clear();
            m_retroarchVersionOf.clear();
        } else if (const std::optional<QString> version = libretro::bundleVersion(program)) {
            // RetroArch.app opens as an app before it reads its arguments:
            // its version is its bundle's.
            m_retroarchVersion = *version;
            m_retroarchVersionOf = programStamp;
        } else if (const std::optional<QString> version
                   = engineversions::kept(kept, QStringLiteral("retroarch"), programStamp)) {
            m_retroarchVersion = *version;
            m_retroarchVersionOf = programStamp;
            taken = true;
            raiseOwnDownloads();
        } else {
            // The file before's version isn't this one's.
            m_retroarchVersion.clear();
            m_versionRead = askVersion(program, { QStringLiteral("--version") },
                                       [this, program, programStamp, doneWith, kept](const QByteArray &output, bool timedOut) {
                m_versionRead = nullptr;
                m_retroarchVersion = libretro::readVersion(output);
                if (m_retroarchVersion.isEmpty() && !timedOut && program == libretro::packagedProgram()) {
                    // The package's own, which didn't start (a library it
                    // needs isn't on this system: Debian's retroarch package
                    // brings them all): the system's RetroArch from here on,
                    // whose version is asked next.
                    qWarning("[Arcade] the RetroArch that came with OSD/OS did not start, the system's is used: %s",
                             qPrintable(QString::fromUtf8(output).simplified().left(200)));
                    libretro::leavePackagedProgram();
                    forgetPrograms();
                    QTimer::singleShot(0, this, &ArcadeBackend::readOwnVersions);
                    return;
                }
                if (doneWith(programStamp, timedOut && m_retroarchVersion.isEmpty())) {
                    m_retroarchVersionOf = programStamp;
                    engineversions::keep(kept, QStringLiteral("retroarch"), programStamp, m_retroarchVersion);
                }
                raiseOwnDownloads();
            });
        }
    }
    // A core's, loaded by a copy of the app, not by this one: one that can't
    // be takes nothing down with it. Into version, with the stamp of the
    // file it is of in versionOf, while read is the copy asked.
    const auto readCore = [this, doneWith, &kept, &taken](const QString &core, QString &version, QString &versionOf,
                                                          QPointer<QProcess> &read, const QString &role) {
        const QString stamp = core.isEmpty() ? QString() : fileStamp(QFileInfo(core));
        if (stamp == versionOf || read || m_coreInfoCommand.isEmpty())
            return;
        version.clear();
        if (core.isEmpty()) {
            versionOf.clear();
            return;
        }
        if (const std::optional<QString> known = engineversions::kept(kept, role, stamp)) {
            version = *known;
            versionOf = stamp;
            taken = true;
            return;
        }
        read = askVersion(m_coreInfoCommand.first(), m_coreInfoCommand.mid(1) << core,
                          [stamp, doneWith, &version, &versionOf, &read, kept, role](const QByteArray &output, bool timedOut) {
            read = nullptr;
            version = libretro::readCoreInfo(output).version;
            if (doneWith(stamp, timedOut && version.isEmpty())) {
                versionOf = stamp;
                engineversions::keep(kept, role, stamp, version);
            }
        });
    };
    readCore(libretro::corePath(m_dataRoot), m_coreVersion, m_coreVersionOf, m_coreInfoRead, QStringLiteral("core"));
    readCore(m_lanPlay ? libretro::lanCorePath(m_dataRoot) : QString(), m_lanCoreVersion, m_lanCoreVersionOf,
             m_lanCoreInfoRead, QStringLiteral("lanCore"));
    readCore(m_lanPlay || m_onlinePlay ? libretro::tadCorePath(m_dataRoot) : QString(), m_tadCoreVersion,
             m_tadCoreVersionOf, m_tadCoreInfoRead, QStringLiteral("tadCore"));
    // As a read that ends says it (askVersion()): the rooms' lines, which
    // say each version against a room's.
    if (taken)
        emit roomsChanged();
}

QProcess *ArcadeBackend::askVersion(const QString &program, const QStringList &arguments,
                                    const std::function<void(const QByteArray &, bool)> &take) {
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    whenOver(process, this, [this, process, take](const ProcessEnd &) {
        take(process->readAll(), process->property("timedOut").toBool());
        process->deleteLater();
        emit roomsChanged();
        // LAN Games' lines, which say it against each room's.
        showLanRooms();
    });
    QTimer::singleShot(m_versionReadMs, process, [process] {
        process->setProperty("timedOut", true);
        process->kill();
    });
    process->setProcessEnvironment(childenv::forProgram(program));
    process->start(program, arguments);
    return process;
}

libretro::JoypadDrivers ArcadeBackend::joypadDrivers(const QString &program) {
    const QString stamp = fileStamp(QFileInfo(program));
    if (stamp == m_joypadDriversOf)
        return m_joypadDrivers;
    libretro::JoypadDrivers drivers;
#if defined(Q_OS_WIN)
    // Every RetroArch for Windows libretro builds has SDL2 (its SDL2.dll),
    // and asking one would start it: as before, SDL2's.
    drivers.known = drivers.sdl2 = true;
#elif defined(Q_OS_MACOS)
    QFile file(program);
    if (file.open(QIODevice::ReadOnly))
        drivers = libretro::readMachOLibraries(libretro::machOLibraries(file));
#else
    // Asked as the game starts, once for each file: RetroArch prints them and
    // ends at once. One that says nothing in time plays on SDL2's, as before,
    // and isn't asked again for this file.
    constexpr int kFeaturesReadMs = 3000;
    QProcess features;
    features.setProcessChannelMode(QProcess::MergedChannels);
    features.setProcessEnvironment(childenv::forProgram(program));
    features.start(program, { QStringLiteral("--features") });
    features.closeWriteChannel();
    if (features.waitForFinished(kFeaturesReadMs)) {
        drivers = libretro::readFeatures(features.readAll());
    } else {
        features.kill();
        features.waitForFinished(1000);
    }
#endif
    m_joypadDrivers = drivers;
    m_joypadDriversOf = stamp;
    return drivers;
}

// A room's name in a list of Online Games' or LAN Games': its engine's mark
// (RetroArch's, a recomp engine's), its game and who hosts it,
// "[CPS2R] Super Street Fighter II Turbo (ann)".
static QString roomName(const QVariantMap &room) {
    const QString tag = room.value(QStringLiteral("tag")).toString();
    const QString name = QStringLiteral("%1 (%2)").arg(room.value(QStringLiteral("title")).toString(),
                                                       room.value(QStringLiteral("host")).toString());
    return tag.isEmpty() ? name : QStringLiteral("[%1] %2").arg(tag, name);
}

// A room's row in the tree, of RetroArch's lobby or of the local network
// (lan), with what is said of it under its name; a recomp engine's with its
// engine, and whether it is watched rather than joined (watch).
static QVariantMap roomEntry(const QVariantMap &room, bool lan, const QString &detail) {
    const QString host = room.value(QStringLiteral("host")).toString();
    QVariantMap entry{ { QStringLiteral("name"), roomName(room) },
                       { QStringLiteral("path"), QStringLiteral("%1:%2").arg(lan ? QStringLiteral("lan") : QStringLiteral("room"))
                                                                        .arg(room.value(QStringLiteral("id")).toInt()) },
                       { QStringLiteral("isFolder"), false },
                       { QStringLiteral("kind"), QStringLiteral("room") },
                       { QStringLiteral("game"), room.value(QStringLiteral("set")) },
                       { QStringLiteral("room"), room.value(QStringLiteral("id")) },
                       { QStringLiteral("host"), host },
                       { QStringLiteral("detail"), detail },
                       { QStringLiteral("password"), room.value(QStringLiteral("password")).toBool() } };
    if (lan)
        entry.insert(QStringLiteral("lan"), true);
    // Its files to be had from its host first (getLanGame()).
    if (room.value(QStringLiteral("get")).toBool())
        entry.insert(QStringLiteral("get"), true);
    if (room.contains(QStringLiteral("watch"))) {
        entry.insert(QStringLiteral("engine"), room.value(QStringLiteral("engine")));
        entry.insert(QStringLiteral("watch"), room.value(QStringLiteral("watch")));
    }
    return entry;
}

// A folder's row saying why it has no room, a filter's status ({ name,
// detail }) as a line of the tree.
static QVariantMap messageEntry(const QString &path, const QVariantMap &status) {
    return { { QStringLiteral("name"), status.value(QStringLiteral("name")) },
             { QStringLiteral("path"), path },
             { QStringLiteral("isFolder"), false },
             { QStringLiteral("kind"), QStringLiteral("message") },
             { QStringLiteral("detail"), status.value(QStringLiteral("detail")) } };
}

QVariantList ArcadeBackend::roomEntries() const {
    QVariantList entries;
    for (const QVariant &value : rooms()) {
        const QVariantMap room = value.toMap();
        const QString country = room.value(QStringLiteral("country")).toString().toUpper();
        // A recomp engine's match: whose, in which lobby, under way or not.
        if (room.contains(QStringLiteral("watch"))) {
            const QVariantMap info = room.value(QStringLiteral("info")).toMap();
            entries << roomEntry(room, false,
                                 QStringLiteral("%1 by %2 in %3's lobby • %4")
                                     .arg(room.value(QStringLiteral("watch")).toBool() ? QStringLiteral("Under way, hosted")
                                                                                       : QStringLiteral("Hosted"),
                                          room.value(QStringLiteral("host")).toString(),
                                          info.value(QStringLiteral("core")).toString(),
                                          info.value(QStringLiteral("file")).toString()));
            continue;
        }
        entries << roomEntry(room, false,
                             QStringLiteral("Hosted by %1%2 • %3")
                                 .arg(room.value(QStringLiteral("host")).toString(),
                                      country.isEmpty() ? QString() : QStringLiteral(" in ") + country,
                                      m_sets.value(room.value(QStringLiteral("set")).toString())));
    }
    if (entries.isEmpty())
        entries << messageEntry(QStringLiteral("online/none"), lobbyStatus());
    // The whole lobby, of every core (Lobby.qml).
    entries << QVariantMap{ { QStringLiteral("name"), QStringLiteral("RetroArch Lobby") },
                            { QStringLiteral("path"), QStringLiteral("lobby") },
                            { QStringLiteral("isFolder"), false },
                            { QStringLiteral("kind"), QStringLiteral("lobby") },
                            { QStringLiteral("detail"), QStringLiteral("Every game hosted in RetroArch's lobby, of every core, "
                                                                       "and what the lobby says of each") } };
    // Join by Code last: a recomp engine's match out of its lobby, by the
    // code its host's game shows (JoinCode.qml), in the engines that take
    // one, which the line under the tree names (Rooms.codeAbout()).
    if (const std::optional<QVariantMap> code = codeRow()) {
        entries << QVariantMap{ { QStringLiteral("name"), code->value(QStringLiteral("title")) },
                                { QStringLiteral("path"), QStringLiteral("code") },
                                { QStringLiteral("isFolder"), false },
                                { QStringLiteral("kind"), QStringLiteral("code") },
                                { QStringLiteral("engines"),
                                  code->value(QStringLiteral("info")).toMap().value(QStringLiteral("engines")) } };
    }
    return entries;
}

void ArcadeBackend::refreshLanRooms() {
    if (!m_lanPlay)
        return;
    // Ours too, which the rooms are matched against.
    readOwnVersions();
    m_lan->query();
}

void ArcadeBackend::showLanRooms() {
    // Not as a game starts or plays (an answer still on its way as it was
    // chosen, a version read that ends then): the lists are made again once
    // it is over, as the rooms are asked for again.
    if (!m_lanPlay || !m_lan->asked() || running())
        return;
    if (QVariantList shown = lanRoomEntries(); shown != m_lanShown) {
        m_lanShown = std::move(shown);
        emit entriesReady(QStringLiteral("lan"));
        // The folder itself, there for its rooms alone.
        if (!fbneoReady() && !recompPlaysNet(true))
            emit entriesReady(QStringLiteral("top"));
        emit gamesChanged();
    }
}

QVariantList ArcadeBackend::lanRoomEntries() const {
    QVariantList entries;
    for (const QVariant &value : lanRooms()) {
        const QVariantMap room = value.toMap();
        entries << roomEntry(room, true, room.value(QStringLiteral("detail")).toString());
    }
    if (entries.isEmpty())
        entries << messageEntry(QStringLiteral("lan/none"), lanStatus());
    return entries;
}

QVariantMap ArcadeBackend::lanStatus() const {
    // The engines first: without FinalBurn Neo, or a recomp engine that
    // plays on the local network, no game hosted there is one to join.
    if (!fbneoReady() && !recompPlaysNet(true))
        return filterSays(QStringLiteral("FinalBurn Neo Not Installed"),
                          QStringLiteral("LAN games play in FinalBurn Neo or a recomp engine: Settings → Arcade"));
    if (!m_lan->asked())
        return filterSays(QStringLiteral("Asking the Local Network…"),
                          QStringLiteral("A game hosted on this network comes here as soon as it is found"));
    if (!m_lan->problem().isEmpty())
        return filterSays(QStringLiteral("Network Not Reachable"), m_lan->problem());
    return filterSays(QStringLiteral("No LAN Games"),
                      QStringLiteral("No one on this network hosts a game you have: host one from a game's options"));
}

QVariantMap ArcadeBackend::lobbyStatus() const {
    // As the tree's Online Games says it (roomEntries()): RetroArch's lobby
    // where FinalBurn Neo is ready, and that of each recomp engine on here.
    const bool retroarch = fbneoReady();
    QStringList lobbies;
    QStringList problems;
    bool reading = retroarch && !m_roomsRead;
    if (retroarch) {
        lobbies << QStringLiteral("RetroArch's");
        if (!m_roomsProblem.isEmpty())
            problems << m_roomsProblem;
    }
    for (const auto &engine : m_recomps) {
        if (!recompOn(engine->project.id) || !recompnet::playsOnline(engine->project))
            continue;
        lobbies << engine->project.name + QStringLiteral("'s");
        reading = reading || !engine->lobbyRead;
        if (!engine->lobbyProblem.isEmpty())
            problems << engine->lobbyProblem;
    }
    if (lobbies.isEmpty())
        return filterSays(QStringLiteral("FinalBurn Neo Not Installed"),
                          QStringLiteral("Online games play in FinalBurn Neo: Settings → Arcade → FinalBurn Neo"));
    // RetroArch's alone, as it has always said it.
    if (lobbies.size() <= 1 && retroarch) {
        if (!m_roomsRead)
            return filterSays(QStringLiteral("Reading RetroArch's Lobby…"),
                              QStringLiteral("A game hosted there that you have comes here as soon as it is found"));
        if (!m_roomsProblem.isEmpty())
            return filterSays(QStringLiteral("Lobby Not Reachable"), m_roomsProblem);
        return filterSays(QStringLiteral("No Games Online"),
                          QStringLiteral("No one in RetroArch's lobby hosts a game you have: host one from a game's options"));
    }
    if (reading)
        return filterSays(lobbies.size() == 1 ? QStringLiteral("Reading the Lobby…") : QStringLiteral("Reading the Lobbies…"),
                          QStringLiteral("A game hosted there that you have comes here as soon as it is found"));
    if (!problems.isEmpty() && problems.size() == lobbies.size())
        return filterSays(QStringLiteral("Lobby Not Reachable"), problems.join(QLatin1Char('\n')));
    // "RetroArch's, CPS-2 Recomp's or SF3comp's lobby".
    QString which = lobbies.constLast();
    if (lobbies.size() > 1)
        which = lobbies.mid(0, lobbies.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" or ") + which;
    return filterSays(QStringLiteral("No Games Online"),
                      QStringLiteral("No one in %1 lobby hosts a game you have: host one from a game's options").arg(which));
}

QVariantMap ArcadeBackend::filterStatus(const QString &filter) const {
    if (filter == QLatin1String("lan"))
        return lanStatus();
    if (filter == QLatin1String("online")) {
        if (!fbneoReady() && !recompPlaysNet(false))
            return filterSays(QStringLiteral("FinalBurn Neo Not Installed"),
                              QStringLiteral("Online games play in FinalBurn Neo: Settings → Arcade → FinalBurn Neo"));
        return lobbyStatus();
    }
    if (filter == QLatin1String("favorites"))
        return filterSays(QStringLiteral("No Favorites"),
                          QStringLiteral("Hold select on a game and choose Add to Favorites: it comes here"));
    if (filter == QLatin1String("recent"))
        return filterSays(QStringLiteral("No Games Played Yet"),
                          QStringLiteral("The games played last come here, the latest first"));
    return QVariantMap();
}

QString ArcadeBackend::nickname(bool lan) const {
    if (!m_onlineName.isEmpty())
        return m_onlineName;
    const QString device = lan ? device::name() : QString();
    if (!device.isEmpty())
        return device;
    return m_account->user().isEmpty() ? QStringLiteral("OSD-OS") : m_account->user();
}

QString ArcadeBackend::lanDetail(const libretro::Room &room, const QList<lanfiles::File> &files,
                                 const std::optional<LanEngine> &engine) const {
    // Who hosts it, and where: two cabinets of one name told apart.
    QStringList parts{ QStringLiteral("Hosted by %1 at %2 on this network")
                           .arg(room.host.isEmpty() ? QStringLiteral("someone") : room.host,
                                room.joinAddress.section(QLatin1Char('|'), 0, 0)),
                       files.isEmpty() ? m_sets.value(room.game)
                                       : QStringLiteral("Not in your games folder: %1 to download").arg(getSays(files)) };
    if (engine)
        return (parts << engineSays(*engine)).join(QStringLiteral(" • "));
    // Its core and RetroArch against ours, as the lobby's rooms are matched
    // (a room of OSD/OS's LAN core against that core, one of TAD reComp's
    // against its core).
    const bool tad = room.core == libretro::kTadCoreName;
    const QString &yourCore = room.core == libretro::kLanCoreName ? m_lanCoreVersion : tad ? m_tadCoreVersion : m_coreVersion;
    const QString coreName = tad ? QStringLiteral("TAD reComp") : QStringLiteral("FinalBurn Neo");
    const QString core = coreMatch(room.coreVersion, yourCore);
    const QString retroarch = retroarchMatch(room.retroarch, m_retroarchVersion);
    if (core == QLatin1String("other"))
        parts << QStringLiteral("Its %1 is %2, yours %3").arg(coreName, room.coreVersion, yourCore);
    if (retroarch == QLatin1String("other"))
        parts << QStringLiteral("Its RetroArch is %1, yours %2").arg(room.retroarch, m_retroarchVersion);
    if (core == QLatin1String("same") && retroarch == QLatin1String("same"))
        parts << QStringLiteral("The same %1 and RetroArch as yours").arg(coreName);
    return parts.join(QStringLiteral(" • "));
}

void ArcadeBackend::feedCoins() {
    const qint64 now = m_coinClock.elapsed();
    if (m_coinsFrom < 0) {
        // Until the game runs, as its core says it does: RetroArch's log
        // read as it grows, the end of what was read kept for a line read in
        // two parts.
        if (now > kCoinWaitMs || !m_launcher->isBusy()) {
            qWarning("[Arcade] %s: the game was not seen running, its credits not put in", qPrintable(m_playing));
            stopCoins();
            return;
        }
        QFile log(retroarchHome() + QStringLiteral("/last.log"));
        if (!log.open(QIODevice::ReadOnly) || log.size() <= m_coinLogRead || !log.seek(m_coinLogRead))
            return;
        m_coinLogTail += log.readAll();
        m_coinLogRead = log.pos();
        const QByteArray started(libretro::startedLine(m_playingCore));
        if (!m_coinLogTail.contains(started)) {
            m_coinLogTail = m_coinLogTail.right(started.size());
            return;
        }
        m_coinLogTail.clear();
        m_coinsFrom = now + mame::kCoinDelayMs;
        m_coinFeed->setInterval(kCoinTickMs);
        return;
    }
    if (now < m_coinsFrom)
        return;
    // Down or let go, sent every tick: RetroArch on Windows lets go of a
    // button in a frame without a message.
    bool done = false;
    const bool down = libretro::coinDown(now - m_coinsFrom, m_coins, &done);
    if (m_coinPort != 0)
        m_coinSocket->writeDatagram(libretro::remotePadMessage(libretro::kRetroPadSelect, down), QHostAddress::LocalHost,
                                    m_coinPort);
    else if (down != m_coinKeyDown && (coinkey::press(m_launcher->processId(), down) || !down))
        m_coinKeyDown = down;
    if (done) {
        qInfo("[Arcade] %s: %d credit(s) put in", qPrintable(m_playing), m_coins);
        stopCoins();
    }
}

void ArcadeBackend::stopCoins() {
    if (m_coinKeyDown)
        coinkey::press(0, false);
    m_coinKeyDown = false;
    m_coinFeed->stop();
    m_coins = 0;
    m_coinPort = 0;
    m_coinsFrom = -1;
    m_coinLogTail.clear();
}

QString ArcadeBackend::networkGameLine(const libretro::NetplaySummary &summary) const {
    using Netplay = libretro::Launch::Netplay;
    const QString sync = m_playingLanSync == libretro::Launch::LanSync::Follow ? QStringLiteral("Smooth")
                                                                               : QStringLiteral("Responsive");
    QString how;
    switch (m_playingNetplay) {
    case Netplay::Host: how = QStringLiteral("hosted online through ") + m_playingRelay; break;
    case Netplay::Join: how = QStringLiteral("joined online"); break;
    case Netplay::LanHost: how = QStringLiteral("hosted on the LAN, ") + sync; break;
    case Netplay::LanJoin: how = QStringLiteral("joined on the LAN"); break;
    case Netplay::None: break;
    }
    // Whether it had a password, never which.
    if (m_playingPassword)
        how += QStringLiteral(", with a password");
    const qint64 seconds = (m_playClock.elapsed() + 500) / 1000;
    return QStringLiteral("%1, %2, %3 min %4 s; %5")
        .arg(m_playing, how)
        .arg(seconds / 60)
        .arg(seconds % 60)
        .arg(summary.text());
}

void ArcadeBackend::watchNetplay() {
    // RetroArch that can't host or join (the host not reached, the handshake
    // refused, its port taken) says so once on its screen and plays the game
    // alone, as if nothing had been asked; so it does too, joining, once the
    // host has left, and unthrottled when it was catching up with it then.
    // Its log says so, a line at a time as it goes: read as it grows while
    // the game starts, joining for as long as it goes on, and the game
    // stopped at the first such line. The end then says why (fbneoNotice()).
    const bool hosting = libretro::hosts(m_playingNetplay);
    const bool lanHost = m_playingNetplay == libretro::Launch::Netplay::LanHost;
    if ((hosting && !lanHost && m_playClock.elapsed() > kNetplayWatchFor) || !m_launcher->isBusy()) {
        m_netplayWatch->stop();
        return;
    }
    QFile log(retroarchHome() + QStringLiteral("/last.log"));
    if (!log.open(QIODevice::ReadOnly) || log.size() <= m_netplayLogRead || !log.seek(m_netplayLogRead))
        return;
    m_netplayLogTail += log.readAll();
    m_netplayLogRead = log.pos();
    // Whole lines: the last may be half written.
    const qsizetype end = m_netplayLogTail.lastIndexOf('\n');
    if (end < 0)
        return;
    const QList<QByteArray> lines = m_netplayLogTail.left(end).split('\n');
    m_netplayLogTail.remove(0, end + 1);
    for (const QByteArray &line : lines) {
        const QString text = QString::fromUtf8(line);
        // A client gone: its ports looked at against the connections left.
        if (lanHost && libretro::isClientHangup(text))
            m_lan->clientLeft();
        m_netplayLog.read(text);
        const QString failure = m_netplayLog.failure();
        if (failure.isEmpty() && !m_netplayLog.hostLeft())
            continue;
        if (m_netplayLog.hostLeft())
            qWarning("[Arcade] %s: the host left the game, and RetroArch plays on alone: stopped", qPrintable(m_playing));
        else
            qWarning("[Arcade] %s: RetroArch plays on alone, \"%s\": stopped", qPrintable(m_playing), qPrintable(failure));
        m_netplayWatch->stop();
        m_launcher->requestStop();
        return;
    }
}

QString ArcadeBackend::fbneoNotice(int exitCode, const QString &reason, const libretro::Run &run) const {
    if (reason == QLatin1String("ok"))
        return QString();
    // What to do next, where another engine plays it.
    const QString other = otherEngines(m_playingEngine);
    if (reason == QLatin1String("failed_to_start"))
        return QStringLiteral("RetroArch did not start") + other;
    // Over the network, the game RetroArch couldn't set up and went on with
    // alone: why, in its words.
    if (m_playingNetplay != libretro::Launch::Netplay::None && !run.netplayFailure.isEmpty()) {
        QString notice = QStringLiteral("Could not %1 the game: %2")
                             .arg(libretro::hosts(m_playingNetplay) ? QStringLiteral("host") : QStringLiteral("join"),
                                  run.netplayFailure);
        if (run.netplayFailure.startsWith(QLatin1String("Failed to connect to host")))
            notice += QStringLiteral("\nThe host didn't answer: its game may have ended, or a firewall there keeps the port closed");
        // RetroArch's words for a connection the host ended before it said
        // what it plays, as it does when it doesn't take the password: with
        // one typed, said plainly, and that it is asked for again (nothing
        // keeps it).
        else if (m_playingPassword && run.netplayFailure.startsWith(QLatin1String("Incorrect password")))
            notice += QStringLiteral("\nThe host didn't take the password: choose the game again to type it again");
        return notice;
    }
    // Joined: the host gone, after which RetroArch played on alone, stopped
    // (watchNetplay()) or not yet.
    if (reason == QLatin1String("stopped") && run.hostLeft && !libretro::hosts(m_playingNetplay))
        return QStringLiteral("The host left the game");
    if (reason == QLatin1String("stopped"))
        return QStringLiteral("The game was stopped");
    if (m_launcher->lastRunCrashed())
        return QStringLiteral("RetroArch closed unexpectedly (signal %1)").arg(exitCode) + other;
    if (!run.missing.isEmpty()) {
        QString files = run.missing.mid(0, 3).join(QStringLiteral(", "));
        if (run.missing.size() > 3)
            files += QStringLiteral(" and %1 more").arg(run.missing.size() - 3);
        // No other engine to play it in: one MAME doesn't know, one played
        // online, or with no MAME.
        if (other.isEmpty())
            return QStringLiteral("Missing %1: the set may be for another version of FinalBurn Neo\n"
                                  "Or a BIOS set it needs isn't in the games folder").arg(files);
        return QStringLiteral("Missing %1: FinalBurn Neo's sets aren't always MAME's").arg(files) + other;
    }
    if (!run.started && exitCode == 0 && m_playingCore == libretro::Core::Tad)
        return (run.coreError.isEmpty() ? QStringLiteral("TAD reComp could not start the game")
                                        : QStringLiteral("TAD reComp could not start the game: ") + run.coreError) + other;
    if (!run.started && exitCode == 0)
        return QStringLiteral("FinalBurn Neo could not start the game: its set may be for another version")
               + (other.isEmpty() ? kCheckRoms : other);
    if (!run.error.isEmpty())
        return QStringLiteral("RetroArch stopped: ") + run.error + other;
    return QStringLiteral("RetroArch closed with error %1").arg(exitCode) + other;
}

QVariantMap ArcadeBackend::fbneoInfo() const {
    const QString core = libretro::corePath(m_dataRoot);
    // The package's core, built from the commit every machine's is
    // (scripts/engines.env), or libretro's newest chosen over it.
    const bool packaged = !core.isEmpty() && core == libretro::packagedCore();
    const bool hasPackaged = QFileInfo::exists(libretro::packagedCore());
    const bool downloaded = !core.isEmpty() && core == libretro::downloadedCore(m_dataRoot);
    // The licence of the core found: the one downloaded with it, the
    // package's, or an older OSD/OS image's.
    QString license = downloaded ? libretro::downloadedLicense(m_dataRoot) : libretro::packagedLicense();
    if (!QFileInfo::exists(license))
        license = downloaded ? libretro::packagedLicense() : libretro::downloadedLicense(m_dataRoot);
    const QString imageLicense = QStringLiteral("/usr/local/share/doc/fbneo/license.txt");
#ifdef OSDOS_MINIZIP
    const bool unpacks = true;
#else
    const bool unpacks = false;
#endif
    return { { QStringLiteral("retroarch"), retroarchPath() },
             { QStringLiteral("core"), core },
             { QStringLiteral("coreDate"), core.isEmpty() ? QString()
                                           : QFileInfo(core).lastModified().toString(QStringLiteral("yyyy-MM-dd")) },
             { QStringLiteral("downloaded"), downloaded },
             { QStringLiteral("packaged"), packaged },
             { QStringLiteral("hasPackaged"), hasPackaged },
             { QStringLiteral("latest"), hasPackaged && downloaded },
             { QStringLiteral("version"), QStringLiteral("%1 (%2)").arg(QLatin1String(OSDOS_FBNEO_COMMIT).left(7),
                                                                         QLatin1String(OSDOS_FBNEO_DATE)) },
             { QStringLiteral("games"), static_cast<int>(m_fbneoMachines.size()) },
             { QStringLiteral("license"), QFileInfo::exists(license) ? license
                                          : QFileInfo::exists(imageLicense) ? imageLicense : QString() },
             { QStringLiteral("canDownload"), unpacks && !FbneoInstaller::defaultSource().core.isEmpty() },
             { QStringLiteral("canDownloadRetroarch"), ProgramInstaller::retroarch(m_dataRoot).available },
             { QStringLiteral("retroarchDownloadVersion"), ProgramInstaller::retroarch(m_dataRoot).version },
             { QStringLiteral("retroarchDownloaded"), !retroarchPath().isEmpty()
                                                      && retroarchPath() == libretro::downloadedRetroArch(m_dataRoot) },
             // The package's own, built with TLS (the Linux arm64 one's).
             { QStringLiteral("retroarchPackaged"), !retroarchPath().isEmpty()
                                                    && retroarchPath() == libretro::packagedProgram() } };
}

QString ArcadeBackend::fbneoLicenseText() const {
    QFile file(fbneoInfo().value(QStringLiteral("license")).toString());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

void ArcadeBackend::useOwnFbneo() {
    if (m_installer->running())
        return;
    // The newest core downloaded goes, its list and licence with it: the
    // package's plays again.
    for (const QString &file : { libretro::latestChosenMarker(m_dataRoot), libretro::downloadedCore(m_dataRoot),
                                 libretro::downloadedDat(m_dataRoot), libretro::downloadedLicense(m_dataRoot) }) {
        if (QFileInfo::exists(file) && !QFile::remove(file))
            qWarning("[Arcade] %s could not be removed", qPrintable(file));
    }
    m_fbneoMessage.clear();
    refresh();
    emit fbneoChanged();
}

void ArcadeBackend::downloadFbneo() {
    // Not beside a game, which may be playing the core to be replaced.
    if (m_installer->running() || running())
        return;
    m_fbneoMessage.clear();
    FbneoInstaller::Source source = FbneoInstaller::defaultSource();
    if (!m_fbneoCoreArchive.isEmpty())
        source.core = m_fbneoCoreArchive;
    m_installer->start(source);
    emit fbneoChanged();
}

bool ArcadeBackend::fbneoDownloading() const {
    return m_installer->running();
}

int ArcadeBackend::fbneoProgress() const {
    return m_installer->progress();
}

void ArcadeBackend::downloadRetroArch() {
    // Not beside a game, which may be playing in the RetroArch to be
    // replaced.
    if (m_retroarchInstaller->running() || running())
        return;
    m_retroarchMessage.clear();
    ProgramInstaller::Source source = ProgramInstaller::retroarch(m_dataRoot);
    source.unasked = m_retroarchRaise.raising;
    m_retroarchInstaller->start(source);
    emit fbneoChanged();
}

bool ArcadeBackend::retroarchDownloading() const {
    return m_retroarchInstaller->running();
}

int ArcadeBackend::retroarchProgress() const {
    return m_retroarchInstaller->progress();
}

QVariantMap ArcadeBackend::mameInfo() const {
    const QString program = mamePath();
    const QString plugins = pluginsPath();
    return { { QStringLiteral("mame"), program },
             { QStringLiteral("downloaded"), !program.isEmpty() && program == mame::downloadedMame(m_dataRoot) },
             { QStringLiteral("canDownload"), ProgramInstaller::mame(m_dataRoot).available },
             { QStringLiteral("downloadVersion"), ProgramInstaller::mame(m_dataRoot).version },
             { QStringLiteral("plugins"), !plugins.isEmpty() },
             { QStringLiteral("pluginsFolder"), plugins } };
}


void ArcadeBackend::downloadMame() {
    // Not beside a game, which may be playing in the MAME to be replaced.
    if (m_mameInstaller->running() || m_launcher->isBusy())
        return;
    m_mameMessage.clear();
    ProgramInstaller::Source source = mameSource(m_dataRoot, m_mameArchive, m_mameArchiveSha256);
    source.unasked = m_mameRaise.raising;
    // Nor beside a batch MAME is asked about, which would be running from
    // the folder the download puts its MAME in: stopped, as for a game
    // starting, and asked again should the download fail. A download that
    // succeeds reads every set anew (the installer's finished()). Neither
    // is started again, nor a check's part, until it has ended
    // (mameMayRun()).
    if (source.available)
        pauseScan();
    m_romCheck->pause();
    m_mameInstaller->start(source);
    emit mameChanged();
}

QString ArcadeBackend::recompSystem() const {
    return recomp::systemOf(m_recompOs, m_recompArch);
}

ArcadeBackend::RecompEngine *ArcadeBackend::recompOf(const QString &engine) const {
    if (engine.isEmpty())
        return nullptr;
    for (const auto &e : m_recomps) {
        if (e->project.id == engine)
            return e.get();
    }
    return nullptr;
}

QList<recomp::Project> ArcadeBackend::recompProjects() const {
    QList<recomp::Project> projects;
    for (const auto &engine : m_recomps)
        projects << engine->project;
    return projects;
}

const recomp::Project *ArcadeBackend::recompProject(const QString &engine) const {
    const RecompEngine *e = recompOf(engine);
    return e ? &e->project : nullptr;
}

QString ArcadeBackend::recompFolder(const RecompEngine &engine) const {
    return recomp::installFolder(engine.project, m_dataRoot);
}

QString ArcadeBackend::recompCatalogPath(const RecompEngine &engine) const {
    return m_appRoot + QStringLiteral("/modules/arcade/") + engine.project.sets;
}

QString ArcadeBackend::recompPackagedFolder(const RecompEngine &engine) const {
    const QString folder = recomp::packagedFolder(engine.project, libretro::packageLibraryFolder());
    if (!QFileInfo(folder).isDir())
        return QString();
    // Its programs, not a folder left behind: one of its games' at least.
    const recomp::Catalog &catalog = recompCatalog(engine.project.id);
    for (const recomp::Game &game : catalog.games) {
        if (QFileInfo(folder + QLatin1Char('/') + game.id).isFile())
            return folder;
    }
    return QString();
}

QString ArcadeBackend::recompProgramsFolder(const RecompEngine &engine) const {
    if (programs().recompPackaged.contains(engine.project.id))
        return programs().recomp.value(engine.project.id);
    return recomp::programsFolder(engine.project, recompFolder(engine), recompSystem());
}

QString ArcadeBackend::recompProgram(const RecompEngine &engine, const QString &id) const {
    if (programs().recompPackaged.contains(engine.project.id))
        return programs().recomp.value(engine.project.id) + QLatin1Char('/') + id;
    return recomp::programPath(engine.project, recompFolder(engine), recompSystem(), id);
}

bool ArcadeBackend::recompDownloadable(const RecompEngine &engine) const {
    const QString system = recompSystem();
    return !system.isEmpty() && !recomp::sha256Of(engine.project, system).isEmpty()
           && QFileInfo::exists(recompCatalogPath(engine));
}

bool ArcadeBackend::recompOffered(const RecompEngine &engine) const {
    return recompDownloadable(engine) || programs().recompPackaged.contains(engine.project.id);
}

void ArcadeBackend::setRecompSystem(const QString &os, const QString &arch) {
    m_recompOs = os;
    m_recompArch = arch;
    forgetPrograms();
}

void ArcadeBackend::setRecompArchive(const QString &engine, const QUrl &url, const QString &sha256) {
    if (RecompEngine *e = recompOf(engine)) {
        e->archive = url;
        e->sha256 = sha256;
    }
}

bool ArcadeBackend::recompInstalled(const QString &engine) const {
    return programs().recomp.contains(engine);
}

bool ArcadeBackend::recompWanted(const QString &engine) const {
    const auto saved = m_recompOn.constFind(engine);
    return saved == m_recompOn.cend() ? recompInstalled(engine) : isOn(*saved, false);
}

bool ArcadeBackend::recompOn(const QString &engine) const {
    return recompInstalled(engine) && recompWanted(engine);
}

void ArcadeBackend::setRecompOn(const QString &id, bool on) {
    if (!recompOf(id))
        return;
    // Comes back through onSettingChanged(), where the app hands it on.
    if (m_appCore && !m_appCore->save_setting(kModuleId, QStringLiteral("recomp_on.") + id, on))
        return;
    const QVariantMap before = m_recompOn;
    m_recompOn.insert(id, on);
    turnRecomps(before);
    // On already, and not here: its download failed, and is asked for again.
    if (on && !recompInstalled(id))
        downloadRecomp(id);
}

void ArcadeBackend::turnRecomps(const QVariantMap &before) {
    bool changed = false;
    for (const auto &engine : m_recomps) {
        const QString &id = engine->project.id;
        const auto saved = before.constFind(id);
        const bool here = recompInstalled(id);
        const bool on = recompWanted(id);
        if (on == (saved == before.cend() ? here : isOn(*saved, false)))
            continue;
        changed = true;
        qInfo("[Arcade] %s turned %s", qPrintable(engine->project.name), on ? "on" : "off");
        engine->raiseFailures = 0;
        if (here) {
            // Its sets checked, or what it said of them forgotten, and its
            // rooms.
            if (!on)
                forgetRecompLobby(*engine);
            startRecompCheck(*engine);
        } else if (on) {
            downloadRecomp(id);
        } else {
            // Its download stopped, or no longer waited for. One being
            // unpacked is there in a moment, and off.
            engine->message.clear();
            if (!engine->installer->cancel() && std::exchange(engine->waiting, false))
                engine->raising = false;
        }
    }
    if (!changed)
        return;
    // The lists that have its games, and what stands in the games' way.
    invalidate();
    emit gamesChanged();
    if (!m_dirty)
        tellProblem();
    emit recompChanged();
}

QVariantMap ArcadeBackend::recompQuestion(const RecompEngine &engine) {
    QString size = engine.project.size;
    if (!size.isEmpty())
        size[0] = size.at(0).toUpper();
    return { { QStringLiteral("question"), QStringLiteral("Download %1?").arg(engine.project.name) },
             // (in memory, where OSD/OS runs from the disc)
             { QStringLiteral("about"), (disc::running()
                                             ? QStringLiteral("%1 to download. OSD/OS runs from the disc now: it is gone"
                                                              " once the PC is off. Install to Disk keeps it")
                                             : QStringLiteral("%1 to download, and up to three times that on the disk"))
                                            .arg(size.isEmpty() ? QStringLiteral("Hundreds of megabytes") : size) },
             { QStringLiteral("verb"), QStringLiteral("Download") } };
}

QVariantMap ArcadeBackend::recompRow(const RecompEngine &engine) const {
    const QString &id = engine.project.id;
    const bool here = recompInstalled(id);
    const bool on = recompWanted(id);
    // How it stands, in a word, and what more there is to say of it.
    QString label;
    QString note;
    if (engine.removing) {
        label = QStringLiteral("Removing");
    } else if (!on) {
        label = QStringLiteral("Off");
    } else if (engine.installer->paused()) {
        label = QStringLiteral("Waiting");
        note = QStringLiteral("Its download goes on a moment after the video or the game on the screen");
    } else if (engine.installer->running()) {
        label = QStringLiteral("%1%").arg(engine.installer->progress());
    } else if (engine.waiting) {
        label = QStringLiteral("Waiting");
        note = recompDownloading() ? QStringLiteral("Its download starts once %1's has ended").arg(recompDownloading()->project.name)
                                   : QStringLiteral("Its download starts once there is more room on the disk");
    } else if (here) {
        label = QStringLiteral("On");
        note = engine.message;
    } else if (!engine.message.isEmpty()) {
        label = QStringLiteral("Failed");
        note = QStringLiteral("Not downloaded: %1").arg(engine.message);
    } else {
        label = QStringLiteral("Waiting");
        note = QStringLiteral("Not downloaded yet: it is tried again by itself in a while");
    }
    QVariantMap row{ { QStringLiteral("id"), on ? QStringLiteral("on") : QStringLiteral("off") },
                     { QStringLiteral("label"), label }, { QStringLiteral("on"), on }, { QStringLiteral("note"), note } };
    if (!here)
        row.insert(QStringLiteral("ask"), recompQuestion(engine));
    return row;
}

void ArcadeBackend::recompRows() {
    m_recompRowsAsked = true;
    for (const auto &engine : m_recomps)
        emit dynamicOptionsReady(QStringLiteral("recomp_on.") + engine->project.id, QVariantList{ recompRow(*engine) });
}

void ArcadeBackend::showRecompRows() {
    if (m_recompRowsAsked)
        recompRows();
}

QVariantList ArcadeBackend::get_menu_entries() {
    QVariantList rows;
    for (const auto &engine : m_recomps) {
        const QString &id = engine->project.id;
        if (isOn(m_recompMenu.value(id), false) && recompOn(id))
            rows << QVariantMap{ { QStringLiteral("name"), engine->project.name },
                                 { QStringLiteral("params"), QVariantMap{ { QStringLiteral("engineList"), id } } } };
    }
    return rows;
}

void ArcadeBackend::setRecompOnMenu(const QString &id, bool shown) {
    if (!recompOf(id) || !m_appCore)
        return;
    if (m_appCore->save_setting(kModuleId, QStringLiteral("recomp_menu.") + id, shown)) {
        m_recompMenu.insert(id, shown);
        emit recompChanged();
    }
}

QVariantMap ArcadeBackend::recompInfo(const QString &id) const {
    const RecompEngine *engine = recompOf(id);
    if (!engine)
        return {};
    const recomp::Project &project = engine->project;
    const QString system = recompSystem();
    const bool installed = recompInstalled(id);
    const bool offered = recompOffered(*engine);
    // The package's own programs: nothing to download or remove.
    const bool packaged = programs().recompPackaged.contains(id);
    const QString folder = packaged ? recompProgramsFolder(*engine) : recompFolder(*engine);
    const QString version = recompSourceVersion(*engine);
    const qsizetype failed = std::count_if(engine->verdicts.cbegin(), engine->verdicts.cend(),
                                           [](const recomp::Verdict &v) { return !v.ok; });
    // Those it plays: not one the version installed has no program for.
    const qsizetype played = std::count_if(engine->verdicts.keyBegin(), engine->verdicts.keyEnd(),
                                           [this, &id](const QString &set) { return recompPlays(id, set); });
#ifdef OSDOS_MINIZIP
    const bool unpacks = true;
#else
    const bool unpacks = false;
#endif
    QString why = packaged ? QString() : recomp::unavailableReason(project, m_recompOs, m_recompArch);
    if (why.isEmpty() && !QFileInfo::exists(recompCatalogPath(*engine)))
        why = QStringLiteral("This OSD/OS has no list of the sets it plays (%1)").arg(recompCatalogPath(*engine));
    if (why.isEmpty() && !packaged && !unpacks)
        why = QStringLiteral("This build of OSD/OS can't unpack its download (no minizip and zlib)");
    return { { QStringLiteral("name"), project.name },
             { QStringLiteral("about"), project.about },
             { QStringLiteral("license"), project.license },
             { QStringLiteral("size"), project.size },
             { QStringLiteral("repo"), project.repo },
             { QStringLiteral("offered"), offered },
             { QStringLiteral("why"), why },
             { QStringLiteral("packaged"), packaged },
             { QStringLiteral("installed"), installed },
             { QStringLiteral("on"), recompWanted(id) },
             { QStringLiteral("onMenu"), isOn(m_recompMenu.value(id), false) },
             { QStringLiteral("ask"), installed ? QVariantMap() : recompQuestion(*engine) },
             { QStringLiteral("folder"), folder },
             { QStringLiteral("version"), version },
             { QStringLiteral("pinned"), project.version },
             { QStringLiteral("canDownload"), !packaged && recompDownloadable(*engine) && unpacks },
             { QStringLiteral("archive"), recomp::archiveName(project, system) },
             { QStringLiteral("games"), int(played) },
             { QStringLiteral("failed"), recompOn(id) ? int(failed) : 0 },
             { QStringLiteral("checking"), engine->checking },
             { QStringLiteral("downloading"), engine->installer->running() },
             { QStringLiteral("waiting"), engine->waiting },
             { QStringLiteral("paused"), engine->installer->paused() },
             { QStringLiteral("makingRoom"), engine->waiting && m_packing },
             { QStringLiteral("waitingFor"), engine->waiting && recompDownloading()
                                                 ? recompDownloading()->project.name : QString() },
             { QStringLiteral("progress"), engine->installer->progress() },
             { QStringLiteral("message"), engine->message },
             { QStringLiteral("notice"), engine->notice && !engine->message.isEmpty() },
             { QStringLiteral("removeFailed"), engine->removeFailed && !engine->message.isEmpty() },
             { QStringLiteral("removing"), engine->removing } };
}

const ArcadeBackend::RecompEngine *ArcadeBackend::recompDownloading() const {
    for (const auto &engine : m_recomps) {
        if (engine->installer->running())
            return engine.get();
    }
    return nullptr;
}

void ArcadeBackend::startWaitingRecomp() {
    // Not beside a game, whose sound and picture hundreds of megabytes to
    // download and unpack would disturb: once it has ended.
    if (running())
        return;
    for (const auto &engine : m_recomps) {
        if (!std::exchange(engine->waiting, false))
            continue;
        downloadRecomp(engine->project.id);
        if (engine->installer->running() || engine->waiting)
            return;
        // Not started (a game of its own playing): a raise is tried again
        // at the next chance.
        engine->raising = false;
    }
    emit recompChanged();
}

void ArcadeBackend::downloadRecomp(const QString &id) {
    RecompEngine *engine = recompOf(id);
    // Not over the programs of a game playing, nor while they are taken
    // away.
    if (!engine || engine->installer->running() || engine->waiting || engine->removing
        || recompBusy(id) || programs().recompPackaged.contains(id))
        return;
    engine->message.clear();
    engine->removeFailed = false;
    // One engine's download at a time: each needs room for its archive, its
    // files unpacked and the version before at once, and two at once could
    // fail where each alone passes. This one waits, and starts as the one
    // under way ends; or as the programs here are packed, where the disk is
    // short (makeRecompRoom()).
    if (recompDownloading() || makeRecompRoom()) {
        engine->waiting = true;
        emit recompChanged();
        return;
    }
    ProgramInstaller::Source source = ProgramInstaller::recomp(engine->project, m_dataRoot, recompSystem());
    if (!engine->archive.isEmpty()) {
        source.archive = engine->archive;
        source.sha256 = engine->sha256;
    }
    source.unasked = engine->raising;
    engine->installer->start(source);
    emit recompChanged();
}

void ArcadeBackend::removeRecomp(const QString &id) {
    RecompEngine *engine = recompOf(id);
    if (!engine || engine->installer->running() || engine->waiting || engine->removing
        || recompBusy(id) || programs().recompPackaged.contains(id))
        return;
    // Off, or it would be downloaded again (raiseRecomps()).
    setRecompOn(id, false);
    engine->removing = true;
    engine->message.clear();
    engine->removeFailed = false;
    emit recompChanged();
    // Hundreds of megabytes of files: off the app's thread. None of them
    // being packed meanwhile.
    if (m_packing)
        m_packing->end();
    const QString folder = recompFolder(*engine);
    // What came of a download of it cut short goes too.
    ProgramInstaller::removeLeftovers(recomp::installFolder(engine->project, m_dataRoot));
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, folder, id] {
        watcher->deleteLater();
        RecompEngine *engine = recompOf(id);
        engine->removing = false;
        // Its rooms with it.
        forgetRecompLobby(*engine);
        if (watcher->result()) {
            qInfo("[Arcade] %s removed from %s", qPrintable(engine->project.name), qPrintable(folder));
        } else {
            engine->message = QStringLiteral("%1 could not be removed whole").arg(folder);
            engine->notice = false;
            engine->removeFailed = true;
            qWarning("[Arcade] %s", qPrintable(engine->message));
        }
        forgetPrograms();
        invalidate();
        refresh();
        emit gamesChanged();
        emit recompChanged();
    });
    watcher->setFuture(QtConcurrent::run([folder, packed = m_packed]() mutable {
        packed.waitForFinished();
        return QDir(folder).removeRecursively();
    }));
}

const recomp::Catalog &ArcadeBackend::recompCatalog(const QString &id) const {
    static const recomp::Catalog none;
    const RecompEngine *engine = recompOf(id);
    if (!engine)
        return none;
    if (!engine->catalog) {
        QString why;
        const QString path = recompCatalogPath(*engine);
        engine->catalog = recomp::readCatalog(path, &why);
        if (!why.isEmpty() && QFileInfo::exists(path))
            qWarning("[Arcade] %s's list of sets: %s", qPrintable(engine->project.name), qPrintable(why));
    }
    return *engine->catalog;
}

const recomp::Verdict *ArcadeBackend::recompVerdict(const QString &id, const QString &set) const {
    const RecompEngine *engine = recompOf(id);
    if (!engine || !recompOn(id))
        return nullptr;
    const auto it = engine->verdicts.constFind(set);
    return it == engine->verdicts.constEnd() ? nullptr : &*it;
}

bool ArcadeBackend::recompPlays(const QString &id, const QString &set) const {
    const recomp::Verdict *verdict = recompVerdict(id, set);
    if (!verdict || !verdict->ok)
        return false;
    const recomp::Game *game = recompCatalog(id).gameOf(set);
    return game && recompHas(*recompOf(id), game->id);
}

bool ArcadeBackend::recompHas(const RecompEngine &engine, const QString &game) const {
    const QString program = recompProgram(engine, game);
    QHash<QString, bool> &known = programs().recompHas;
    const auto it = known.constFind(program);
    return it != known.cend() ? *it : *known.insert(program, recomp::hasProgram(program));
}

bool ArcadeBackend::recompAwaited(const QString &set) const {
    const QString chosen = m_engines.value(set).toString();
    if (chosen == QLatin1String("mame") || chosen == QLatin1String("fbneo"))
        return false;
    return std::any_of(m_recomps.cbegin(), m_recomps.cend(), [this, &set](const auto &engine) {
        const QString &id = engine->project.id;
        return (engine->checking || !engine->verdictsLoaded) && !engine->verdicts.contains(set) && recompOn(id)
               && recompCatalog(id).gameOf(set);
    });
}

QString ArcadeBackend::recompFor(const QString &set) const {
    for (const auto &engine : m_recomps) {
        if (recompPlays(engine->project.id, set))
            return engine->project.id;
    }
    return QString();
}

bool ArcadeBackend::recompChecking(const QString &id) const {
    const RecompEngine *engine = recompOf(id);
    return engine && engine->checking;
}

namespace {

// What the engine's programs read a set as, for its check's file: "" for
// every kind, which a file without the key says.
QString recompReads(const QStringList &formats) {
    for (const QLatin1String kind : { QLatin1String("zip"), QLatin1String("7z"), QLatin1String("folder") }) {
        if (!formats.contains(kind))
            return formats.join(QLatin1Char(','));
    }
    return QString();
}

// A check made for the same list and the same kinds read holds.
QHash<QString, recomp::Verdict> readRecompVerdicts(const QString &path, const QString &version, const QString &reads) {
    QHash<QString, recomp::Verdict> verdicts;
    QJsonObject json;
    QString why;
    if (!filetext::readJsonObject(path, &json, &why) || json.value(QLatin1String("version")).toInt() != 1
        || json.value(QLatin1String("sets")).isUndefined() || json.value(QLatin1String("list")).toString() != version
        || json.value(QLatin1String("reads")).toString() != reads)
        return verdicts;
    const QJsonObject sets = json.value(QLatin1String("sets")).toObject();
    for (auto it = sets.constBegin(); it != sets.constEnd(); ++it) {
        const QJsonObject o = it.value().toObject();
        recomp::Verdict verdict;
        verdict.ok = o.value(QLatin1String("ok")).toBool();
        verdict.problem = o.value(QLatin1String("problem")).toString();
        verdict.copy = o.value(QLatin1String("copy")).toBool();
        const QJsonObject stamps = o.value(QLatin1String("stamps")).toObject();
        for (auto s = stamps.constBegin(); s != stamps.constEnd(); ++s)
            verdict.stamps.insert(s.key(), s.value().toString());
        verdicts.insert(it.key(), verdict);
    }
    return verdicts;
}

QByteArray recompVerdictsJson(const QHash<QString, recomp::Verdict> &verdicts, const QString &version,
                              const QString &reads) {
    QJsonObject sets;
    for (auto it = verdicts.constBegin(); it != verdicts.constEnd(); ++it) {
        QJsonObject stamps;
        for (auto s = it->stamps.constBegin(); s != it->stamps.constEnd(); ++s)
            stamps.insert(s.key(), s.value());
        QJsonObject o{ { QStringLiteral("ok"), it->ok }, { QStringLiteral("stamps"), stamps } };
        if (!it->problem.isEmpty())
            o.insert(QStringLiteral("problem"), it->problem);
        if (it->copy)
            o.insert(QStringLiteral("copy"), true);
        sets.insert(it.key(), o);
    }
    QJsonObject json{ { QStringLiteral("version"), 1 }, { QStringLiteral("list"), version },
                      { QStringLiteral("sets"), sets } };
    if (!reads.isEmpty())
        json.insert(QStringLiteral("reads"), reads);
    return QJsonDocument(json).toJson(QJsonDocument::Compact);
}

} // namespace

void ArcadeBackend::startRecompChecks() {
    for (const auto &engine : m_recomps)
        startRecompCheck(*engine);
}

void ArcadeBackend::startRecompCheck(RecompEngine &engine) {
    const QString id = engine.project.id;
    // Not installed, or off: nothing of it holds, and nothing is read. What
    // it said of the sets is in its file, for when it is back.
    if (!recompOn(id)) {
        engine.verdictsLoaded = false;
        if (!engine.verdicts.isEmpty()) {
            engine.verdicts.clear();
            invalidate();
            emit gamesChanged();
            emit recompChanged();
        }
        return;
    }
    if (engine.checking) {
        engine.checkAgain = true;
        return;
    }
    const recomp::Catalog catalog = recompCatalog(id);
    // The folder's sets it knows, by their file there.
    QList<std::pair<QString, QString>> sets;
    for (auto it = m_sets.cbegin(); it != m_sets.cend(); ++it) {
        if (catalog.gameOf(it.key()))
            sets.append({ it.key(), m_gamesFolder + QLatin1Char('/') + it.value() });
    }
    const bool load = !std::exchange(engine.verdictsLoaded, true);
    // What its programs read as they are installed now: the verdicts made
    // for other kinds (an engine updated since, which reads .7z sets itself)
    // don't hold.
    const QStringList formats = recompFormats(engine);
    const bool sameFormats = std::exchange(engine.verdictsFormats, formats) == formats;
    engine.checking = true;
    emit recompChanged();
    whenDone(QtConcurrent::run([catalog, sets, load, before = sameFormats ? engine.verdicts : QHash<QString, recomp::Verdict>(),
                       file = recompCheckFile(engine), formats, reads = recompReads(formats)]() {
        QHash<QString, recomp::Verdict> kept = load ? readRecompVerdicts(file, catalog.version, reads) : before;
        QHash<QString, recomp::Verdict> verdicts;
        for (const auto &[set, path] : sets) {
            const recomp::Game *game = catalog.gameOf(set);
            const auto was = kept.constFind(set);
            if (was != kept.constEnd() && was->stamps == recomp::stampsOf(*game, path)) {
                verdicts.insert(set, *was);
                continue;
            }
            // As its programs read it, a copy of it made where they don't.
            verdicts.insert(set, recomp::checkSet(*game, set, path, formats));
        }
        // Kept for the next start, written whole.
        const QByteArray json = recompVerdictsJson(verdicts, catalog.version, reads);
        if (json != filetext::readText(file, 16 * 1024 * 1024)) {
            QDir().mkpath(QFileInfo(file).absolutePath());
            if (!writeFileAtomically(file, json))
                qWarning("[Arcade] %s could not be written", qPrintable(file));
        }
        return verdicts;
    }), [this, id](const QHash<QString, recomp::Verdict> &verdicts) {
        RecompEngine *engine = recompOf(id);
        engine->checking = false;
        // The games list only what plays and why not: a check that found
        // every set as it was leaves the list alone.
        bool changed = false;
        // Taken away meanwhile, or turned off: nothing of it holds.
        if (!recompOn(id)) {
            engine->verdictsLoaded = false;
            changed = !engine->verdicts.isEmpty();
            engine->verdicts.clear();
        } else {
            changed = verdicts.size() != engine->verdicts.size();
            for (auto it = verdicts.cbegin(); it != verdicts.cend(); ++it) {
                const auto before = engine->verdicts.constFind(it.key());
                if (before == engine->verdicts.constEnd() || before->ok != it->ok || before->problem != it->problem) {
                    changed = true;
                    qInfo("[Arcade] %s's check of %s: %s", qPrintable(engine->project.name), qPrintable(it.key()),
                          it->ok ? "it plays" : qPrintable(it->problem));
                }
            }
            engine->verdicts = verdicts;
            // The copies of sets that are gone, or that now play from their
            // own file, taken away, and any cut short: not while a game of it
            // plays or waits on one.
            if (!recompBusy(id)) {
                QSet<QString> keep;
                for (auto it = verdicts.cbegin(); it != verdicts.cend(); ++it) {
                    if (it->ok && it->copy)
                        keep.insert(it.key());
                }
                recomp::dropCopies(recomp::copiesFolder(engine->project, m_dataRoot), keep);
            }
        }
        if (changed) {
            invalidate();
            emit gamesChanged();
        }
        emit recompChanged();
        if (std::exchange(engine->checkAgain, false))
            startRecompCheck(*engine);
    });
}

bool ArcadeBackend::mameDownloading() const {
    return m_mameInstaller->running();
}

int ArcadeBackend::mameProgress() const {
    return m_mameInstaller->progress();
}

// ---------------------------------------------------------------------------
// The RetroAchievements account (RetroAchievementsAccount).

QString ArcadeBackend::achievementsUser() const {
    return m_account->user();
}

QString ArcadeBackend::achievementsState() const {
    return m_account->state();
}

QString ArcadeBackend::achievementsMessage() const {
    return m_account->message();
}

bool ArcadeBackend::achievementsKey() const {
    return !m_account->key().isEmpty();
}

bool ArcadeBackend::achievementsKeyRefused() const {
    return m_account->keyRefused();
}

bool ArcadeBackend::achievementsKeyWorks() const {
    return m_account->keyWorks();
}

void ArcadeBackend::signInAchievements(const QString &user, const QString &password) {
    m_account->signIn(user, password);
}

void ArcadeBackend::signOutAchievements() {
    m_account->signOut();
}

void ArcadeBackend::setAchievementsKey(const QString &key) {
    m_account->setKey(key);
}

void ArcadeBackend::checkAchievementsKey() {
    m_account->checkKey();
}

void ArcadeBackend::takeSetupAccount() {
    m_account->takeSetupAccount();
}

void ArcadeBackend::setSignInCore(const QString &path) {
    m_account->setSignInCore(path);
}

void ArcadeBackend::setSetupRetryInterval(int ms) {
    m_account->setSetupRetryInterval(ms);
}

QVariantMap ArcadeBackend::leaderboard(const QString &set) {
    const QString file = m_sets.value(set);
    if (!m_achievements || m_account->key().isEmpty() || file.isEmpty() || engineOf(set) != QLatin1String("fbneo"))
        return { { QStringLiteral("state"), QStringLiteral("off") } };
    return m_retroAchievements->board(file);
}

void ArcadeBackend::setAchievementsServers(const QUrl &api, const QUrl &media) {
    m_retroAchievements->setServers(api, media);
}

QVariantMap ArcadeBackend::gameAchievements(const QString &set) {
    const QString file = m_sets.value(set);
    if (file.isEmpty() || isUnrecognized(set))
        return { { QStringLiteral("state"), QStringLiteral("none") } };
    if (m_account->key().isEmpty())
        return { { QStringLiteral("state"), QStringLiteral("nokey") } };
    if (m_account->keyRefused())
        return { { QStringLiteral("state"), QStringLiteral("refused") } };
    return m_retroAchievements->achievements(file);
}

QVariantMap ArcadeBackend::achievementCount(const QString &set) {
    const QVariantMap found = gameAchievements(set);
    const QVariantList achievements = found.value(QStringLiteral("achievements")).toList();
    int earned = 0;
    for (const QVariant &achievement : achievements) {
        if (!achievement.toMap().value(QStringLiteral("earned")).toString().isEmpty())
            ++earned;
    }
    return { { QStringLiteral("state"), found.value(QStringLiteral("state")) },
             { QStringLiteral("earned"), earned },
             { QStringLiteral("total"), int(achievements.size()) },
             { QStringLiteral("progress"), found.value(QStringLiteral("progress")).toBool() } };
}

QStringList ArcadeBackend::statusIcons() const {
    QStringList icons;
    if (m_highScores)
        icons << QStringLiteral("hiscore");
    const QString account = achievementsState();
    if (m_achievements && (account == QLatin1String("signedIn") || account == QLatin1String("pending")
                           || account == QLatin1String("checking")))
        icons << QStringLiteral("trophy");
    if (m_onlinePlay)
        icons << QStringLiteral("globe");
    if (m_lanPlay)
        icons << QStringLiteral("network");
    return icons;
}

QString ArcadeBackend::noticeFor(int exitCode, const QString &reason) const {
    if (reason == QLatin1String("ok"))
        return QString();
    if (reason == QLatin1String("failed_to_start"))
        return QStringLiteral("MAME did not start");
    if (reason == QLatin1String("stopped"))
        return QStringLiteral("The game was stopped");
    const QString output = m_launcher->outputText();
    if (m_launcher->lastRunCrashed()) {
        // Nothing MAME printed says why: it didn't get to.
        return QStringLiteral("MAME closed unexpectedly (signal %1)\n"
                              "Try another MAME Video in Settings → Arcade → Emulator Video").arg(exitCode);
    }
    switch (exitCode) {
    case kMissingFiles: {
        const mame::Missing missing = mame::missingFiles(output);
        const QString other = otherEngines(QStringLiteral("mame"));
        const QString next = other.isEmpty() ? kCheckRoms : other;
        if (missing.files.isEmpty())
            return QStringLiteral("Files the game needs are missing") + next;
        QString files = missing.files.mid(0, 3).join(QStringLiteral(", "));
        if (missing.files.size() > 3)
            files += QStringLiteral(" and %1 more").arg(missing.files.size() - 3);
        // As the sets are in the folder (a zip, a 7z or a folder of files);
        // one that isn't there, as a zip.
        QStringList sets;
        for (const QString &set : missing.sets) {
            sets << (!m_sets.contains(set)     ? set + QStringLiteral(".zip")
                     : m_folders.contains(set) ? m_sets.value(set) + QLatin1Char('/')
                                               : m_sets.value(set));
        }
        return (sets.isEmpty() ? QStringLiteral("Missing %1").arg(files)
                               : QStringLiteral("Missing %1, looked for in %2").arg(files, sets.join(QStringLiteral(", ")))) + next;
    }
    case kNoSuchSystem:
        return QStringLiteral("MAME has no game called ") + m_playing;
    case kInvalidConfig:
        return QStringLiteral("MAME's settings are not right: ") + mame::lastError(output);
    default: {
        const QString line = mame::lastError(output);
        if (line.isEmpty())
            return QStringLiteral("MAME closed with error %1").arg(exitCode);
        QString notice = QStringLiteral("MAME stopped: ") + line;
        // MAME's picture: Emulator Video's MAME Video may draw it another way.
        static const QRegularExpression video(QStringLiteral("opengl|bgfx|video|render|window|display|egl|drm"),
                                              QRegularExpression::CaseInsensitiveOption);
        if (video.match(line).hasMatch())
            notice += QStringLiteral("\nTry another MAME Video in Settings → Arcade → Emulator Video");
        return notice;
    }
    }
}

// --- The link to the local network (lanLinkWarning()) ---

void ArcadeBackend::setLinkSources(QObject *wifi, QObject *bluetooth) {
    m_linkWifi = wifi;
    m_linkBluetooth = bluetooth;
}

QString ArcadeBackend::lanLinkWarning(int room) const {
    if (!m_linkWifi || !m_linkBluetooth)
        return QString();
    QHostAddress peer;
    if (room >= 0) {
        for (const libretro::Room &r : m_lan->rooms()) {
            if (r.id == room) {
                peer = QHostAddress(r.joinAddress.section(QLatin1Char('|'), 0, 0));
                break;
            }
        }
        if (peer.isNull())
            return QString();
    }
    const QString route = linkadvice::routeInterface(
        QString::fromLatin1(filetext::readText(legacy::env("PROC_NET_DIR", QStringLiteral("/proc/net")) + QStringLiteral("/route"), 1 << 20)),
        peer);
    const QVariantMap wifi = m_linkWifi->property("current").toMap();
    const QString line = linkadvice::warning(route, m_linkWifi->property("state").toString(), wifi,
                                             m_linkBluetooth->property("inputConnected").toBool());
    if (line != m_linkWarningLogged) {
        m_linkWarningLogged = line;
        if (!line.isEmpty())
            qInfo("[Arcade] LAN game over %s at %u MHz with a Bluetooth input device connected: %s",
                  qPrintable(route), wifi.value(QStringLiteral("frequency")).toUInt(), qPrintable(line));
    }
    return line;
}
