#include "Libretro.h"
#include "Mame.h"
#include "../../input/ControllerProfile.h"
#include "../../util/Flatpak.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>
#include <QVersionNumber>
#include <QXmlStreamReader>
#include <QtEndian>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <utility>

namespace libretro {

namespace {

#if defined(Q_OS_MACOS)
const QString kCoreFile = QStringLiteral("fbneo_libretro.dylib");
const QString kLanCoreFile = QStringLiteral("osdos_lan_libretro.dylib");
const QString kTadCoreFile = QStringLiteral("tadrecomp_libretro.dylib");
#elif defined(Q_OS_WIN)
const QString kCoreFile = QStringLiteral("fbneo_libretro.dll");
const QString kLanCoreFile = QStringLiteral("osdos_lan_libretro.dll");
const QString kTadCoreFile = QStringLiteral("tadrecomp_libretro.dll");
#else
const QString kCoreFile = QStringLiteral("fbneo_libretro.so");
const QString kLanCoreFile = QStringLiteral("osdos_lan_libretro.so");
const QString kTadCoreFile = QStringLiteral("tadrecomp_libretro.so");
#endif
// Their info files, named as RetroArch looks for them: the core's, without
// the extension.
const QString kCoreInfoFile = QStringLiteral("fbneo_libretro.info");
const QString kLanCoreInfoFile = QStringLiteral("osdos_lan_libretro.info");
const QString kTadCoreInfoFile = QStringLiteral("tadrecomp_libretro.info");

QString firstFile(const QStringList &candidates) {
    for (const QString &candidate : candidates) {
        if (QFileInfo(candidate).isFile())
            return candidate;
    }
    return QString();
}

// Set once the package's RetroArch is found not to start (leavePackagedProgram()).
std::atomic<bool> g_packagedProgramLeft { false };
// A test's folder in place of the prefix (setPackagePrefix()).
QString g_packagePrefix;

// The prefix the app is installed under: the folder above its own
// (/usr/local for /usr/local/bin/osdos).
QString packagePrefix() {
    if (!g_packagePrefix.isEmpty())
        return g_packagePrefix;
    return QDir::cleanPath(QCoreApplication::applicationDirPath() + QStringLiteral("/.."));
}

// RetroArch's built-in Standard Gamepad (SDL2_DEFAULT_BINDS in its
// input_autodetect_builtin.c): each RetroPad input on SDL's game controller
// buttons and axes, a player's binds without "input_playerN_". The right
// stick's Y is the left's way round, down on +3: 1.20.0's table has it
// upside down (r_y_plus on -3), which RetroArch's later sources put right,
// and FinalBurn Neo's games that aim with the right stick and TAD reComp's
// trackball sets read it.
constexpr std::pair<const char *, const char *> kStandardGamepad[] = {
    { "a_btn", "1" }, { "b_btn", "0" }, { "x_btn", "3" }, { "y_btn", "2" },
    { "start_btn", "6" }, { "select_btn", "4" },
    { "up_btn", "11" }, { "down_btn", "12" }, { "left_btn", "13" }, { "right_btn", "14" },
    { "l_btn", "9" }, { "r_btn", "10" }, { "l2_axis", "+4" }, { "r2_axis", "+5" },
    { "l3_btn", "7" }, { "r3_btn", "8" },
    { "l_x_plus_axis", "+0" }, { "l_x_minus_axis", "-0" }, { "l_y_plus_axis", "+1" }, { "l_y_minus_axis", "-1" },
    { "r_x_plus_axis", "+2" }, { "r_x_minus_axis", "-2" }, { "r_y_plus_axis", "+3" }, { "r_y_minus_axis", "-3" },
};

// An arcade panel's, a JAMMA board's stick as SDL maps osdos-jamma's pad
// (buttons 1 to 6 on A, B, X, Y and the shoulders, 7 and 8 on the
// triggers, Coin on Back, the joystick on the left stick's axes): the
// cabinet's two rows of buttons, 1 to 3 above and 4 to 6 below, where
// FinalBurn Neo's 6-Button Panel has them (Y X L above, B A R below), 7 and
// 8 where it reads them (R2, then L2), and the joystick on the D-pad too,
// where the games read their directions.
constexpr std::pair<const char *, const char *> kArcadePanel[] = {
    { "y_btn", "0" }, { "x_btn", "1" }, { "l_btn", "2" },
    { "b_btn", "3" }, { "a_btn", "9" }, { "r_btn", "10" },
    { "start_btn", "6" }, { "select_btn", "4" },
    { "up_axis", "-1" }, { "down_axis", "+1" }, { "left_axis", "-0" }, { "right_axis", "+0" },
    { "r2_axis", "+4" }, { "l2_axis", "+5" },
    { "l_x_plus_axis", "+0" }, { "l_x_minus_axis", "-0" }, { "l_y_plus_axis", "+1" }, { "l_y_minus_axis", "-1" },
};

// The same panel under RetroArch's Classic controller types (online, from a
// host without a panel, or one that isn't OSD/OS): FinalBurn Neo then reads
// a game's buttons 1 to 6 on B, A, Y, X, R and L (its FIRE01 to FIRE06: the
// first column's bottom and top, the second's, then the third's bottom, R,
// and top, L), 7 and 8 on R2 and L2 as the panel does. So numbered, the
// cabinet's buttons play a game's buttons by number; a fighter's punches
// and kicks, which Classic lays over a pad's two rows, aren't the panel's
// rows, which only the 6-Button Panel has.
constexpr std::pair<const char *, const char *> kArcadePanelClassic[] = {
    { "b_btn", "0" }, { "a_btn", "1" }, { "y_btn", "2" }, { "x_btn", "3" },
    { "r_btn", "9" }, { "l_btn", "10" },
    { "start_btn", "6" }, { "select_btn", "4" },
    { "up_axis", "-1" }, { "down_axis", "+1" }, { "left_axis", "-0" }, { "right_axis", "+0" },
    { "r2_axis", "+4" }, { "l2_axis", "+5" },
    { "l_x_plus_axis", "+0" }, { "l_x_minus_axis", "-0" }, { "l_y_plus_axis", "+1" }, { "l_y_minus_axis", "-1" },
};

// A pad's left stick as the joystick beside its D-pad, as a panel's is: the
// stick's directions pressed as the D-pad's. Off line FinalBurn Neo reads
// the stick itself, but online RetroArch sends only the buttons of a port
// the host has as a plain RetroPad (every port but the 6-Button Panel's), so
// a stick reaches the game only as these.
constexpr std::pair<const char *, const char *> kStickAsJoystick[] = {
    { "up_axis", "-1" }, { "down_axis", "+1" }, { "left_axis", "-0" }, { "right_axis", "+0" },
};

// RetroArch's hotkeys that configText() takes off the keyboard ("nul"), each
// a key of its config as input_<name>: every one of 1.20.0's (its
// configuration.c's meta binds, whose defaults config.def.keybinds.h gives)
// and of the versions after it a Mac or Windows may have, which an older
// RetroArch doesn't read; all but exit_emulator (Esc) and menu_toggle (F1).
constexpr const char *kHotkeysOff[] = {
    "enable_hotkey", "close_content", "reset", "toggle_fast_forward", "hold_fast_forward", "toggle_slowmotion",
    "hold_slowmotion", "rewind", "pause_toggle", "frame_advance", "audio_mute", "volume_up", "volume_down",
    "load_state", "save_state", "state_slot_increase", "state_slot_decrease", "play_replay", "record_replay",
    "halt_replay", "replay_slot_increase", "replay_slot_decrease", "disk_eject_toggle", "disk_next", "disk_prev",
    "shader_toggle", "shader_next", "shader_prev", "cheat_toggle", "cheat_index_plus", "cheat_index_minus",
    "screenshot", "recording_toggle", "streaming_toggle", "grab_mouse_toggle", "game_focus_toggle",
    "toggle_fullscreen", "desktop_menu_toggle", "toggle_vrr_runloop", "runahead_toggle", "preempt_toggle",
    "fps_toggle", "toggle_statistics", "ai_service", "netplay_ping_toggle", "netplay_host_toggle",
    "netplay_game_watch", "netplay_player_chat", "netplay_fade_chat_toggle", "overlay_next", "osk_toggle",
    // Later versions'.
    "blank_unused_toggle", "headset_edit_screens", "headset_recenter", "headset_view_toggle",
    "laser_pointer_toggle", "next_replay_checkpoint", "prev_replay_checkpoint", "save_replay_checkpoint",
    "shader_hold", "turbo_fire_toggle", "video_filter_toggle",
};

// FinalBurn Neo's name for RetroArch, which names its remap folder and file.
const QLatin1String kCoreName("FinalBurn Neo");
// How the remap file OSD/OS writes begins (remapText()), by which it knows
// the file is its own (ownsRemap()).
const QLatin1String kOwnRemap("# Written by OSD/OS");
// FinalBurn Neo's 6-Button Panel, its RETROPAD_6PANEL:
// RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0).
constexpr int k6ButtonPanel = (1 << 8) | 5;

// Where a player's Arcade Buttons go, Button 1 to 8, Coin and Start: on the
// RetroPad's buttons FinalBurn Neo's 6-Button Panel reads as Button 1 to 8
// (Y X L above, B A R below, as kArcadePanel has a cabinet's; 7 on R2, 8 on
// L2).
const char *const kArcadeSlots[controllers::kArcadeInputs] = { "y", "x", "l", "b", "a", "r", "r2", "l2", "select", "start" };
// And on the RetroPad's buttons a core reads by number on a plain RetroPad,
// as kArcadePanelClassic has a panel's: TAD reComp's Button 1 to 3 on B, A
// and Y, the rest where FinalBurn Neo's Classic types read them.
const char *const kNumberedSlots[controllers::kArcadeInputs] = { "b", "a", "y", "x", "r", "l", "r2", "l2", "select", "start" };
// A pad's buttons as FinalBurn Neo's Classic types play a game of up to four
// buttons by number, as Arcade Buttons for the 6-Button Panel's slots: Button 1
// on the bottom face button (SDL's 0, the RetroPad's B), 2 on the right (A),
// 3 on the left (Y), 4 on the top (X), 5 on R, 6 on L, 7 on R2, 8 on L2. A
// player on Engine's plays so off line, on Classic; online on the Panel
// layout, where every port is the panel, this keeps it so (configText()). A
// game of five buttons or more stays on the panel's own rows, Y X L above and
// B A R below, which are where Classic puts a fighter's punches and kicks.
const char *const kClassicOnPanel[controllers::kArcadeInputs] = { "0", "1", "2", "3", "10", "9", "+5", "+4", "4", "6" };

// Whether the controller types are OSD/OS's to give: not where a file of the
// user's own sets the controllers (Launch::userInput), played alone or
// hosted. Joining, they are the host's either way.
bool ownTypes(const Launch &launch) {
    return !launch.userInput || launch.netplay == Launch::Netplay::Join
           || launch.netplay == Launch::Netplay::LanJoin;
}

// Whether the players' own layouts play, the 6-Button Panel's rows: off line,
// and online on the Panel layout, where every port has that type. Online on
// Classic, RetroArch gives every player the host's Classic types, on which a
// panel's binds would scatter its buttons. Never on TAD reComp's core, which
// has the RetroPad alone, nor where the types aren't OSD/OS's to give
// (ownTypes()): a remap file of the user's own sets the ports' types itself,
// or none, and a player OSD/OS's file would have put on the panel stays on
// RetroArch's Classic.
bool panelsPlay(const Launch &launch) {
    return launch.coreKind != Core::Tad && ownTypes(launch)
           && (launch.netplay == Launch::Netplay::None || launch.layout == Launch::Layout::Panel);
}

// Whether player p (from 0) has Arcade Buttons of their own to play with:
// where the panels play, as one; on TAD reComp's core, where the buttons are
// numbered on a plain RetroPad, wherever they play.
bool withArcade(const Launch &launch, int p) {
    return (launch.coreKind == Core::Tad || panelsPlay(launch)) && !launch.arcade.value(p).isEmpty();
}

// Whether player p (from 0) plays on an arcade panel's layout, a JAMMA
// stick's or their Arcade Buttons'.
bool onPanel(const Launch &launch, int p) {
    return panelsPlay(launch) && (launch.panels.value(p) || withArcade(launch, p));
}

// Whether port p (from 0) is FinalBurn Neo's 6-Button Panel, as remapText()
// sets the ports: off line a player's on a panel (onPanel()); online every
// port on the Panel layout, which a machine joining has from its host. Never
// on TAD reComp's core, nor where the types aren't OSD/OS's to give.
bool panelPort(const Launch &launch, int p) {
    if (launch.coreKind == Core::Tad || !ownTypes(launch))
        return false;
    return launch.netplay == Launch::Netplay::None ? onPanel(launch, p) : launch.layout == Launch::Layout::Panel;
}

// A player's binds with their Arcade Buttons (withArcade()): each on its slot
// (kArcadeSlots, or kNumberedSlots for numbered), a button's number or an
// axis pushed ("nul" the other, and both for none), over the binds the player
// has else, of which any other on one of the pad's inputs those take is let
// go: one input, one of the game's.
QList<std::pair<QByteArray, QString>> arcadeBinds(QList<std::pair<QByteArray, QString>> binds, const QStringList &arcade,
                                                  bool numbered) {
    const QLatin1String nul("nul");
    QSet<QString> taken;
    for (const QString &bind : arcade) {
        if (!bind.isEmpty())
            taken.insert(bind);
    }
    for (auto &[name, value] : binds) {
        if (taken.contains(value))
            value = nul;
    }
    for (int i = 0; i < controllers::kArcadeInputs; ++i) {
        const QString bind = arcade.value(i);
        const bool axis = bind.startsWith(QLatin1Char('+')) || bind.startsWith(QLatin1Char('-'));
        const QByteArray slot(numbered ? kNumberedSlots[i] : kArcadeSlots[i]);
        const std::pair<QByteArray, QString> own[] = {
            { slot + "_btn", !bind.isEmpty() && !axis ? bind : QString(nul) },
            { slot + "_axis", axis ? bind : QString(nul) },
        };
        for (const auto &one : own) {
            const auto it = std::find_if(binds.begin(), binds.end(), [&one](const auto &b) { return b.first == one.first; });
            if (it != binds.end())
                it->second = one.second;
            else
                binds.append(one);
        }
    }
    return binds;
}

// A config's value, in its quotes: RetroArch's parser takes a line's value
// to the next quote, so none in it, nor a line's end.
QString quoted(QString value) {
    value.remove(QLatin1Char('"'));
    value.remove(QLatin1Char('\n'));
    value.remove(QLatin1Char('\r'));
    return QLatin1Char('"') + value + QLatin1Char('"');
}

// A config's line: "key = "value"".
QString configLine(const char *key, const QString &value) {
    return QLatin1String(key) + QStringLiteral(" = ") + quoted(value);
}

QString onOff(bool value) {
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

// RetroArch's "RetroAchievements login failed: <why>": why, or nothing for
// any other line.
std::optional<QString> loginFailure(const QString &line) {
    static const QRegularExpression failed(QStringLiteral("RetroAchievements login failed: (.*)$"));
    const QRegularExpressionMatch match = failed.match(line);
    if (!match.hasMatch())
        return std::nullopt;
    return match.captured(1).trimmed();
}

// The lobby's oldest RetroArch the menu lists rooms of.
const QVersionNumber kOldestRetroArch(1, 9, 1);

// The most rooms of the lobby taken, the newest: it lists a few hundred, and
// an answer as big as one is let be could hold a hundred thousand.
constexpr qsizetype kMostRooms = 1000;

// A name from the lobby, as whoever hosts wrote it: no markup or control
// characters (a view may take '<' for rich text), and not too long.
QString cleaned(const QString &text, int length) {
    QString out;
    for (const QChar c : text) {
        if (c.isPrint() && c != QLatin1Char('<') && c != QLatin1Char('>') && c != QLatin1Char('&'))
            out += c;
    }
    return out.trimmed().left(length);
}

// The set a room plays, by its file's name as its host has it: a short name,
// in lower case, without .zip or .7z; "" for a name that can't be one.
QString setOf(const QString &name) {
    static const QRegularExpression set(QStringLiteral("^[a-z0-9_]{1,32}$"));
    // Or a mod of a set TAD reComp plays, as its editor names one (tadModOf()).
    static const QRegularExpression mod(QStringLiteral("^[a-z0-9_]{1,32}-[a-z0-9_.-]{1,48}$"));
    QString game = name.toLower();
    for (const char *extension : { ".zip", ".7z" }) {
        if (game.endsWith(QLatin1String(extension)))
            game.chop(static_cast<int>(qstrlen(extension)));
    }
    if (set.match(game).hasMatch() || (mod.match(game).hasMatch() && !tadModOf(game).isEmpty()))
        return game;
    return QString();
}

// The lobby's address for a room, "address|port[|session]" as --connect
// takes it, or "" for one that isn't an address, a port and a session.
QString joinAddressOf(const QString &address, int port, const QString &session) {
    static const QRegularExpression host(QStringLiteral("^[0-9A-Za-z.:-]{1,64}$"));
    static const QRegularExpression token(QStringLiteral("^[0-9A-Za-z+/=_-]{0,128}$"));
    if (!host.match(address).hasMatch() || port <= 0 || port > 65535 || !token.match(session).hasMatch())
        return QString();
    return session.isEmpty() ? QStringLiteral("%1|%2").arg(address).arg(port)
                             : QStringLiteral("%1|%2|%3").arg(address).arg(port).arg(session);
}

// The relay a room goes through, by its server's name: RetroArch's own by
// where it is ("us-east1"), another by its whole name; "Unknown" for none.
QString relayName(const QString &server) {
    const QString name = cleaned(server, 64);
    for (const char *own : { ".relay.retroarch.com", ".relay.libretro.com" }) {
        if (name.endsWith(QLatin1String(own)) && name.size() > static_cast<qsizetype>(qstrlen(own)))
            return name.chopped(static_cast<qsizetype>(qstrlen(own)));
    }
    return name.isEmpty() ? QStringLiteral("Unknown") : name;
}

} // namespace

QString programPath(const QString &dataRoot) {
#ifdef Q_OS_WIN
    const QString exe = QStringLiteral("retroarch.exe");
#else
    const QString exe = QStringLiteral("retroarch");
#endif
    const QFileInfo dropIn(dataRoot + QStringLiteral("/bin/") + exe);
    if (dropIn.isFile() && dropIn.isExecutable())
        return dropIn.absoluteFilePath();
    // The package's own before the system's: the same version, with TLS.
    const QString packaged = packagedProgramToPlay(packagedProgram(), QFileInfo::exists(QLatin1String(kSystemCertificates)),
                                                   g_packagedProgramLeft.load());
    if (!packaged.isEmpty())
        return packaged;
    const QString onPath = QStandardPaths::findExecutable(QStringLiteral("retroarch"));
    if (!onPath.isEmpty())
        return onPath;
    QStringList places;
#ifdef Q_OS_WIN
    // The one Settings → Arcade → FinalBurn Neo downloaded, RetroArch's own
    // folder unpacked beside OSD/OS, or where its builds and installers
    // commonly put it.
    const QString appDir = QCoreApplication::applicationDirPath();
    places << downloadedRetroArch(dataRoot)
           << appDir + QStringLiteral("/retroarch.exe") << appDir + QStringLiteral("/RetroArch/retroarch.exe")
           << appDir + QStringLiteral("/RetroArch-Win64/retroarch.exe")
           << QStringLiteral("C:/RetroArch-Win64/retroarch.exe") << QStringLiteral("C:/RetroArch/retroarch.exe")
           << qEnvironmentVariable("ProgramFiles") + QStringLiteral("/RetroArch/retroarch.exe")
           << qEnvironmentVariable("ProgramFiles(x86)") + QStringLiteral("/Steam/steamapps/common/RetroArch/retroarch.exe");
#else
    // Debian's; the BSDs' packages, off a PATH that doesn't reach them; the
    // Mac's RetroArch.app, for everyone or for the user.
    places << QStringLiteral("/usr/bin/retroarch") << QStringLiteral("/usr/local/bin/retroarch")
           << QStringLiteral("/Applications/RetroArch.app/Contents/MacOS/RetroArch")
           << QDir::homePath() + QStringLiteral("/Applications/RetroArch.app/Contents/MacOS/RetroArch");
#endif
    for (const QString &place : std::as_const(places)) {
        const QFileInfo program(place);
        if (program.isFile() && program.isExecutable())
            return program.absoluteFilePath();
    }
#ifdef Q_OS_LINUX
    // Flathub's, last: on SteamOS, whose system takes no package, the one
    // Discover installs.
    return flatpak::launcher(QLatin1String(kFlatpakId));
#else
    return QString();
#endif
}

QString downloadedRetroArch(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/retroarch/RetroArch-Win64/retroarch.exe");
}

QString packagedProgram() {
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    // RetroArch.app and libretro's Windows build have TLS of their own.
    return QString();
#else
    return packagePrefix() + QStringLiteral("/lib/osdos/retroarch");
#endif
}

bool privateGamepad(const QString &program) {
    return !program.isEmpty() && program == packagedProgram();
}

void leavePackagedProgram() {
    g_packagedProgramLeft = true;
}

void setPackagePrefix(const QString &prefix) {
    g_packagePrefix = prefix;
    g_packagedProgramLeft = false;
}

QString packageLibraryFolder() {
    return packagePrefix() + QStringLiteral("/lib/osdos");
}

QString packageShareFolder() {
    return packagePrefix() + QStringLiteral("/share/osdos");
}

QString packagedProgramToPlay(const QString &program, bool certificates, bool left) {
    if (program.isEmpty() || !certificates || left)
        return QString();
    const QFileInfo file(program);
    return file.isFile() && file.isExecutable() ? file.absoluteFilePath() : QString();
}

QString downloadedCore(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/retroarch/cores/") + kCoreFile;
}

QString downloadedDat(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/retroarch/fbneo-arcade.dat");
}

QString downloadedLicense(const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/retroarch/fbneo-license.txt");
}

// Where a package of OSD/OS's keeps FinalBurn Neo's cores: in the bundle's
// Frameworks on a Mac, where its signing takes a library in; beside
// osdos.exe on Windows; else under its prefix.
static QString packageCoreDir() {
#if defined(Q_OS_MACOS)
    return packagePrefix() + QStringLiteral("/Frameworks/");
#elif defined(Q_OS_WIN)
    return QCoreApplication::applicationDirPath() + QLatin1Char('/');
#else
    return packagePrefix() + QStringLiteral("/lib/osdos/");
#endif
}

QString packagedCore() {
    return packageCoreDir() + kCoreFile;
}

QString packagedDat() {
#if defined(Q_OS_MACOS)
    return packagePrefix() + QStringLiteral("/Resources/fbneo-arcade.dat");
#elif defined(Q_OS_WIN)
    return QCoreApplication::applicationDirPath() + QStringLiteral("/fbneo-arcade.dat");
#else
    return packagePrefix() + QStringLiteral("/share/osdos/fbneo/fbneo-arcade.dat");
#endif
}

QString packagedLicense() {
#if defined(Q_OS_MACOS)
    return packagePrefix() + QStringLiteral("/Resources/fbneo-license.txt");
#elif defined(Q_OS_WIN)
    return QCoreApplication::applicationDirPath() + QStringLiteral("/fbneo-license.txt");
#else
    return packagePrefix() + QStringLiteral("/share/osdos/fbneo/license.txt");
#endif
}

QString lanCorePath(const QString &dataRoot) {
    // The package's first, built from the commit every machine's is.
    return firstFile({ packageCoreDir() + kLanCoreFile,
                       QFileInfo(downloadedCore(dataRoot)).path() + QLatin1Char('/') + kLanCoreFile });
}

QString tadCorePath(const QString &dataRoot) {
    // The package's first, as the LAN core's: every machine's from one commit.
    return firstFile({ packageCoreDir() + kTadCoreFile,
                       QFileInfo(downloadedCore(dataRoot)).path() + QLatin1Char('/') + kTadCoreFile });
}

QString tadTitle(const QString &set) {
    // Each game's sets begin with its parent's name, juju aside.
    static const struct { const char *parent; const char *title; } games[] = {
        { "cabal", "Cabal" }, { "toki", "Toki" }, { "juju", "JuJu Densetsu" },
        { "bloodbro", "Blood Bros." }, { "exzisus", "Exzisus" },
    };
    static const QSet<QString> sets{
        QStringLiteral("cabal"),     QStringLiteral("cabala"),    QStringLiteral("cabalukj"),   QStringLiteral("cabaluk"),
        QStringLiteral("cabalus"),   QStringLiteral("cabalus2"),  QStringLiteral("toki"),       QStringLiteral("tokiu"),
        QStringLiteral("tokip"),     QStringLiteral("tokia"),     QStringLiteral("tokiua"),     QStringLiteral("juju"),
        QStringLiteral("bloodbro"),  QStringLiteral("bloodbroj"), QStringLiteral("bloodbroja"), QStringLiteral("bloodbrou"),
        QStringLiteral("bloodbrok"), QStringLiteral("exzisus"),   QStringLiteral("exzisusa"),   QStringLiteral("exzisust"),
    };
    if (!sets.contains(set))
        return QString();
    for (const auto &game : games) {
        if (set.startsWith(QLatin1String(game.parent)))
            return QLatin1String(game.title);
    }
    return QString();
}

bool tadPlays(const QString &set) {
    return !tadTitle(set).isEmpty();
}

QString tadModOf(const QString &name) {
    const qsizetype dash = name.indexOf(QLatin1Char('-'));
    if (dash <= 0 || dash == name.size() - 1)
        return QString();
    const QString set = name.left(dash);
    return tadPlays(set) ? set : QString();
}

std::optional<Core> coreNamed(const QString &name) {
    if (name == kCoreName)
        return Core::FbNeo;
    if (name == kLanCoreName)
        return Core::Lan;
    if (name == kTadCoreName)
        return Core::Tad;
    return std::nullopt;
}

const char *startedLine(Core core) {
    return core == Core::Tad ? kTadStarted : kDriverStarted;
}

qint64 netplayStateSize(const QString &sourceFile, bool lanCore) {
    // The boards whose states are 8 MiB or more, at their largest set's:
    // - Cave's CV1000: 136.75 to 144.75 MiB on FinalBurn Neo's core, its
    //   128 MiB of video memory among them, and 8.75 to 16.75 MiB on
    //   OSD/OS's LAN core, which plays them without it.
    // - Killer Instinct's: its 8.5 MiB of RAM and, under 64 KiB, its CPUs'
    //   and sound's, as its driver's DrvScan() has them, since it doesn't
    //   start on zero-filled ROMs to be measured.
    // The next are Neo Geo CD's (7.8 MiB), SSV's (5.6), and Taito's Under
    // Fire and F3 boards' (4.6).
    static const struct { const char *sourceFile; qint64 size; qint64 lanSize; } boards[] = {
        { "cave/cv1k.cpp", 151780188, 17562464 },
        { "midway/kinst.cpp", 0x890000, 0x890000 },
    };
    for (const auto &board : boards) {
        if (sourceFile == QLatin1String(board.sourceFile))
            return lanCore ? board.lanSize : board.size;
    }
    return 0;
}

qint64 netplayMemory(qint64 stateSize, bool hosting) {
    const qint64 states = stateSize * (hosting ? kHostStates : kJoinStates);
    return std::min(states + (qint64(1) << 30), states * 2);
}

QString latestChosenMarker(const QString &dataRoot) {
    return QFileInfo(downloadedCore(dataRoot)).path() + QStringLiteral("/fbneo-latest-chosen");
}

bool latestChosen(const QString &dataRoot) {
    return QFileInfo::exists(latestChosenMarker(dataRoot)) && QFileInfo::exists(downloadedCore(dataRoot));
}

QString corePath(const QString &dataRoot) {
    // The package's first: every package's is built from the commit
    // scripts/engines.env names, so that machines play together, and an
    // update brings a new one. One downloaded is played only when the user
    // chose libretro's newest over it, or for a build that brought none: a
    // nightly downloaded before OSD/OS brought its own is left aside.
    if (latestChosen(dataRoot))
        return downloadedCore(dataRoot);
    const QString home = QDir::homePath();
    return firstFile({ packagedCore(),
                       downloadedCore(dataRoot),
                       QStringLiteral("/usr/local/lib/libretro/") + kCoreFile,
                       QStringLiteral("/usr/lib/aarch64-linux-gnu/libretro/") + kCoreFile,
                       QStringLiteral("/usr/lib/x86_64-linux-gnu/libretro/") + kCoreFile,
                       QStringLiteral("/usr/lib/libretro/") + kCoreFile,
                       home + QStringLiteral("/.config/retroarch/cores/") + kCoreFile,
                       home + QStringLiteral("/Library/Application Support/RetroArch/cores/") + kCoreFile });
}

QString datPath(const QString &dataRoot) {
    // The list that came with the core played.
    if (latestChosen(dataRoot) && QFileInfo::exists(downloadedDat(dataRoot)))
        return downloadedDat(dataRoot);
    return firstFile({ packagedDat(),
                       downloadedDat(dataRoot),
                       QStringLiteral("/usr/local/share/libretro/fbneo/fbneo-arcade.dat") });
}

QHash<QString, mame::Machine> readDat(const QString &path, QSet<QString> *biosSets) {
    QHash<QString, mame::Machine> games;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return games;
    QXmlStreamReader xml(&file);
    QString name;
    bool bios = false;
    QString description;
    mame::Machine machine;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            // FBNeo's DATs say game; MAME's own, machine.
            if (xml.name() == QLatin1String("game") || xml.name() == QLatin1String("machine")) {
                const QXmlStreamAttributes attributes = xml.attributes();
                name = attributes.value(QLatin1String("name")).toString().toLower();
                bios = attributes.value(QLatin1String("isbios")) == QLatin1String("yes");
                description.clear();
                machine = mame::Machine();
                machine.cloneOf = attributes.value(QLatin1String("cloneof")).toString().toLower();
                machine.romOf = attributes.value(QLatin1String("romof")).toString().toLower();
                // Its driver as MAME names its own (mame::systemOf()).
                const QString source = attributes.value(QLatin1String("sourcefile")).toString();
                const qsizetype file = source.lastIndexOf(QLatin1Char('/')) + 1;
                machine.sourceFile = source.mid(file, 2) == QLatin1String("d_") ? source.left(file) + source.mid(file + 2)
                                                                                 : source;
            } else if (name.isEmpty()) {
                continue;
            } else if (xml.name() == QLatin1String("description")) {
                description = xml.readElementText();
            } else if (xml.name() == QLatin1String("year")) {
                machine.year = xml.readElementText();
            } else if (xml.name() == QLatin1String("manufacturer")) {
                machine.manufacturer = xml.readElementText();
            } else if (xml.name() == QLatin1String("driver")) {
                machine.status = xml.attributes().value(QLatin1String("status")).toString();
            } else if (xml.name() == QLatin1String("video")) {
                const QXmlStreamAttributes attributes = xml.attributes();
                const double x = attributes.value(QLatin1String("aspectx")).toDouble();
                const double y = attributes.value(QLatin1String("aspecty")).toDouble();
                if (x > 0 && y > 0)
                    machine.aspect = x / y;
                if (attributes.value(QLatin1String("orientation")) == QLatin1String("vertical"))
                    machine.rotate = 90;
                // Its size as MAME gives one, before the rotation: the list
                // has a vertical game's as it stands on the glass.
                const int width = attributes.value(QLatin1String("width")).toInt();
                const int height = attributes.value(QLatin1String("height")).toInt();
                if (width > 0 && height > 0) {
                    machine.width = machine.rotate == 90 ? height : width;
                    machine.height = machine.rotate == 90 ? width : height;
                    machine.screens = 1;
                }
            }
        } else if (xml.isEndElement()
                   && (xml.name() == QLatin1String("game") || xml.name() == QLatin1String("machine"))) {
            if (!name.isEmpty() && !bios) {
                machine.name = name;
                machine.description = description.isEmpty() ? name : description;
                games.insert(name, machine);
            } else if (bios && biosSets && !name.isEmpty()) {
                biosSets->insert(name);
            }
            name.clear();
        }
    }
    if (xml.hasError() && xml.error() != QXmlStreamReader::PrematureEndOfDocumentError)
        qWarning("[Arcade] FinalBurn Neo's list %s isn't whole: %s", qPrintable(path),
                 qPrintable(xml.errorString()));
    return games;
}

double viewportAspect(double gameAspect, const QSize &screen, double screenAspect) {
    if (gameAspect <= 0 || screenAspect <= 0 || screen.width() <= 0 || screen.height() <= 0)
        return 0;
    return gameAspect * screen.width() / screen.height() / screenAspect;
}

bool coinDown(qint64 ms, int coins, bool *done) {
    const qint64 each = mame::kCoinHoldMs + mame::kCoinGapMs;
    *done = ms >= qint64(coins) * each;
    return ms >= 0 && !*done && ms % each < mame::kCoinHoldMs;
}

QByteArray remotePadMessage(int button, bool down) {
    // Its port, device, index and id ints, then its state, a uint16_t, the
    // whole padded to 20 bytes, in the machine's own byte order: RetroArch
    // reads it on the same machine, and takes only a message of its size.
    // The player is the port it comes to (network_remote_base_port + user).
    const qint32 fields[4] = { 0, 1 /* RETRO_DEVICE_JOYPAD */, 0, button };
    const quint16 state = down ? 1 : 0;
    QByteArray message(20, '\0');
    std::memcpy(message.data(), fields, sizeof fields);
    std::memcpy(message.data() + sizeof fields, &state, sizeof state);
    return message;
}

QString reservedDevice(const QString &guid, const QString &name, bool byVendor) {
    if (!byVendor) {
        // The mappings are kept without the GUID's checksum (mappingWithoutCrc()).
        // One SDL makes for a pad its own driver knows (XInput's, Raw
        // Input's, HIDAPI's) is named "*": SDL names that pad by its own name.
        const QString key = controllers::mappingWithoutCrc(guid + QLatin1Char(','));
        for (const QString &mapping : controllers::padMappings()) {
            const QString mapped = mapping.section(QLatin1Char(','), 1, 1);
            if (mapping.startsWith(key) && !mapped.isEmpty() && mapped != QLatin1String("*"))
                return mapped;
        }
        return name;
    }
    // SDL's GUID of a USB or Bluetooth pad: its bus, then its vendor and its
    // product, each two bytes little-endian with two of zeros after; any
    // other kind of device has none, and is kept by its name.
    if (guid.size() == 32 && guid.mid(12, 4) == QLatin1String("0000") && guid.mid(20, 4) == QLatin1String("0000")) {
        const QString vendor = guid.mid(10, 2) + guid.mid(8, 2);
        const QString product = guid.mid(18, 2) + guid.mid(16, 2);
        if (vendor != QLatin1String("0000") || product != QLatin1String("0000"))
            return (vendor + QLatin1Char(':') + product).toLower() + QLatin1Char(' ') + name;
    }
    return name;
}

JoypadDrivers readFeatures(const QByteArray &output) {
    JoypadDrivers drivers;
    drivers.known = output.contains("Features:");
    // RetroArch 1.20 prints "  SDL2            - SDL2 input/audio/video
    // drivers: yes", older ones the name on a line of its own and the rest
    // on the next: what follows the description is the same in both.
    drivers.sdl2 = output.contains("SDL2 input/audio/video drivers: yes");
    drivers.udev = output.contains("UDEV/EVDEV input driver: yes");
    return drivers;
}

QStringList machOLibraries(QIODevice &file) {
    const auto big32 = [](const QByteArray &bytes, qsizetype at) {
        return qFromBigEndian<quint32>(bytes.constData() + at);
    };
    const auto little32 = [](const QByteArray &bytes, qsizetype at) {
        return qFromLittleEndian<quint32>(bytes.constData() + at);
    };
    if (!file.seek(0))
        return {};
    const QByteArray head = file.read(8);
    if (head.size() < 8)
        return {};
    // A universal file: its architectures' files, where its table says, the
    // table's numbers big-endian (fat_arch, or fat_arch_64 with 64-bit
    // offsets). Java's class files begin with the same 0xcafebabe, followed
    // by their version, which no table of a few architectures is.
    QList<qint64> offsets;
    const quint32 magic = big32(head, 0);
    if (magic == 0xcafebabe || magic == 0xcafebabf) {
        const quint32 count = big32(head, 4);
        const int entry = magic == 0xcafebabf ? 32 : 20;
        if (count == 0 || count > 16)
            return {};
        const QByteArray table = file.read(qint64(count) * entry);
        if (table.size() < qsizetype(count) * entry)
            return {};
        for (quint32 i = 0; i < count; ++i) {
            const char *at = table.constData() + qsizetype(i) * entry + 8;
            offsets << (magic == 0xcafebabf ? qint64(qFromBigEndian<quint64>(at)) : qint64(qFromBigEndian<quint32>(at)));
        }
    } else {
        offsets << 0;
    }
    QStringList libraries;
    for (const qint64 offset : std::as_const(offsets)) {
        // A Mach-O header, little-endian (every Mac's since the PowerPC):
        // its magic, then how many load commands follow it and their size.
        if (!file.seek(offset))
            continue;
        const QByteArray header = file.read(32);
        if (header.size() < 28)
            continue;
        const quint32 own = little32(header, 0);
        if (own != 0xfeedface && own != 0xfeedfacf)
            continue;
        const quint32 commands = little32(header, 16);
        const quint32 size = little32(header, 20);
        if (size > 16 * 1024 * 1024 || !file.seek(offset + (own == 0xfeedfacf ? 32 : 28)))
            continue;
        const QByteArray loads = file.read(size);
        qsizetype at = 0;
        for (quint32 i = 0; i < commands && at + 12 <= loads.size(); ++i) {
            const quint32 command = little32(loads, at);
            const quint32 length = little32(loads, at + 4);
            if (length < 8 || at + length > loads.size())
                break;
            // LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB,
            // LC_LAZY_LOAD_DYLIB and LC_LOAD_UPWARD_DYLIB: a dylib_command,
            // the library's path at the offset its third field gives.
            const bool library = command == 0xc || command == 0x80000018 || command == 0x8000001f
                                 || command == 0x20 || command == 0x80000023;
            const quint32 name = library ? little32(loads, at + 8) : 0;
            if (library && name >= 12 && name < length) {
                const QByteArray path = loads.mid(at + name, length - name);
                libraries << QString::fromUtf8(path.left(path.indexOf('\0') < 0 ? path.size() : path.indexOf('\0')));
            }
            at += length;
        }
    }
    libraries.removeDuplicates();
    return libraries;
}

JoypadDrivers readMachOLibraries(const QStringList &libraries) {
    JoypadDrivers drivers;
    drivers.known = !libraries.isEmpty();
    for (const QString &library : libraries) {
        if (library.section(QLatin1Char('/'), -1).startsWith(QLatin1String("libSDL2"))
            || library.contains(QLatin1String("SDL2.framework/")))
            drivers.sdl2 = true;
        if (library.contains(QLatin1String("GameController.framework/")))
            drivers.mfi = true;
    }
    return drivers;
}

Joypad joypadFor(const JoypadDrivers &drivers) {
    if (!drivers.known || drivers.sdl2)
        return Joypad::Sdl2;
    return drivers.mfi ? Joypad::Mfi : Joypad::Other;
}

QString joypadName(Joypad joypad, const JoypadDrivers &drivers) {
    switch (joypad) {
    case Joypad::Sdl2:
        return QStringLiteral("sdl2");
    case Joypad::Mfi:
        return QStringLiteral("mfi");
    case Joypad::Other:
        break;
    }
    return drivers.udev ? QStringLiteral("udev") : QString();
}

QString mfiBind(const QString &sdlBind) {
    const QLatin1String nul("nul");
    if (sdlBind.isEmpty() || sdlBind == nul)
        return sdlBind;
    bool number = false;
    const QChar sign = sdlBind.at(0);
    if (sign == QLatin1Char('+') || sign == QLatin1Char('-')) {
        // Both drivers' axes are the left stick's X and Y, the right's, then
        // the triggers', 0 to 5.
        const int axis = sdlBind.mid(1).toInt(&number);
        if (!number || axis < 0 || axis > 5)
            return nul;
        if (axis == 1 || axis == 3)
            return QLatin1Char(sign == QLatin1Char('+') ? '-' : '+') + QString::number(axis);
        return sdlBind;
    }
    // SDL's A, B, X, Y, Back, Guide, Start, the sticks' buttons, the
    // shoulders and the D-pad's up, down, left and right, in mfi's numbers.
    static constexpr int kMfiButtons[] = { 0, 8, 1, 9, 2, 16, 3, 14, 15, 10, 11, 4, 5, 6, 7 };
    const int button = sdlBind.toInt(&number);
    if (!number || button < 0 || button >= int(std::size(kMfiButtons)))
        return nul;
    return QString::number(kMfiButtons[button]);
}

QString configText(const Launch &launch) {
    QStringList lines{ QStringLiteral("# Written by OSD/OS for each game it starts: what is changed here is lost at the next.") };
    const auto set = [&lines](const char *key, const QString &value) { lines << configLine(key, value); };
    const auto on = onOff;
    const bool achievements = !launch.achievementsUser.isEmpty()
                              && (!launch.achievementsToken.isEmpty() || !launch.achievementsPassword.isEmpty());
    // The password only until there is a token, which RetroArch swaps it for.
    const bool swapping = achievements && launch.achievementsToken.isEmpty();
    // A config RetroArch saves on exit only for that token: the rest is
    // written here again each time.
    set("config_save_on_exit", on(swapping));
    // English (RETRO_LANGUAGE_ENGLISH), the language OSD/OS reads RetroArch's
    // log in (readLog(), NetplayLog): left to itself, RetroArch speaks a
    // Windows' own (a German, French, Spanish or Japanese one's, say), and
    // logs its netplay lines in it too.
    set("user_language", QStringLiteral("0"));
    set("video_fullscreen", on(true));
    set("pause_nonactive", on(false));
    // RGUI: its menu reads at a CRT's 240 lines.
    set("menu_driver", QStringLiteral("rgui"));
    set("ui_companion_enable", on(false));
    set("ui_companion_start_on_boot", on(false));
    if (launch.console) {
        // The console's own: no X or Wayland to draw in, read keys from or
        // play sound through (Debian's defaults are a desktop's).
        set("video_driver", QStringLiteral("gl"));
        set("video_context_driver", QStringLiteral("kms"));
        // Emulator Video → Frame Buffers (swapchainImages()): two, so that
        // each frame is flipped onto the screen at the next refresh rather
        // than queued behind the one before; RetroArch's own three otherwise.
        if (launch.swapchainImages > 0)
            set("video_max_swapchain_images", QString::number(launch.swapchainImages));
        // A screen too big or too slow for a game (gameMode()): the mode of
        // this size whose refresh is nearest, as RetroArch's KMS context
        // picks one (drm_ctx.c's gfx_ctx_drm_set_video_mode()).
        if (!launch.modeSize.isEmpty()) {
            set("video_fullscreen_x", QString::number(launch.modeSize.width()));
            set("video_fullscreen_y", QString::number(launch.modeSize.height()));
            set("video_refresh_rate", QString::number(launch.modeRefresh, 'f', 6));
        }
        set("input_driver", QStringLiteral("udev"));
        // Without a card that can play (a USB sound adapter showing only its
        // volume buttons until a cable is in its jack), ALSA fails to start
        // at every game whatever audio_enable says
        // ("failed_to_start_audio_driver"): no driver at all then, as MAME
        // gets -sound none.
        if (launch.sound) {
            set("audio_driver", QStringLiteral("alsa"));
            // ALSA's default: the card Settings → Sound → Audio Output gives
            // (ALSA_CARD); or the device it gives, where ALSA's default on
            // that card doesn't reach it (a PC's HDMI).
            set("audio_device", launch.soundDevice);
        } else {
            set("audio_driver", QStringLiteral("null"));
        }
        set("assets_directory", QStringLiteral("/usr/share/libretro/assets"));
        // Feral's GameMode isn't on the image: off, rather than a warning in
        // every game's log.
        set("gamemode_enable", on(false));
    }
    // RetroArch knows a core by its info file, which it looks for by the
    // name of each core in libretro_directory: a core outside that folder,
    // or one without its file, is taken for one whose states can't be
    // relied on, and no game is hosted or joined with it ("Core does not
    // support netplay"). So the core's own folder, and OSD/OS's file
    // (coreInfoText()), read afresh each time: no cache keeps an older one.
    set("libretro_directory", QFileInfo(launch.core).absolutePath());
    set("libretro_info_path", launch.infoDir);
    set("core_info_cache_enable", on(false));
    set("audio_enable", on(launch.sound));
    // Sound Buffer (soundTuning()): a shorter buffer, so that the sound
    // trails the picture by fewer frames, and a cheaper resampler where the
    // machine has little time to spare; RetroArch's own where none is given.
    if (launch.audioLatency > 0)
        set("audio_latency", QString::number(launch.audioLatency));
    if (launch.resamplerQuality >= 0)
        set("audio_resampler_quality", QString::number(launch.resamplerQuality));
    // Fit to Screen: the whole screen, whatever the game's shape
    // (aspect_ratio_index 24, Full). Otherwise the picture in its shape on a
    // screen whose pixels aren't square (20, Config: the ratio as it is).
    if (launch.fill) {
        set("aspect_ratio_index", QStringLiteral("24"));
        set("video_aspect_ratio_auto", on(false));
    } else if (launch.aspect > 0) {
        set("aspect_ratio_index", QStringLiteral("20"));
        set("video_aspect_ratio", QString::number(launch.aspect, 'f', 6));
        set("video_aspect_ratio_auto", on(false));
    }
    // Its lines whole, the width to the shape (axis 0), fewer times rather
    // than cut (scaling 0); a picture with more lines than the screen is
    // spread over them.
    const bool integerScale = launch.integerScale && !launch.fill;
    set("video_scale_integer", on(integerScale));
    // A monitor on its side: the picture turned to stand upright on it,
    // on top of the turn the core asks for a vertical game; set every time,
    // so that one turned back plays straight again.
    set("video_rotation", QString::number(launch.rotation));
    if (integerScale) {
        set("video_scale_integer_axis", QStringLiteral("0"));
        set("video_scale_integer_scaling", QStringLiteral("0"));
    }
    // Pads as SDL knows them, the menus' own, each player's buttons those of
    // RetroArch's built-in Standard Gamepad: the profile it falls back on
    // for a pad it has none of, Debian shipping none. Written out for every
    // player, with RetroArch's own look-up off, so that it no longer says
    // over the game that each pad has no profile ("not configured, using
    // fallback"); the reservations below still give each player their pad.
    // A pad's left stick is its joystick too (kStickAsJoystick). A player on
    // an arcade panel has its two rows instead (kArcadePanel), and one with
    // Arcade Buttons those, where the panels play (onPanel()); a panel under
    // Classic types its buttons by number (kArcadePanelClassic), as on TAD
    // reComp's core, where Arcade Buttons are numbered too (kNumberedSlots).
    // A RetroArch without SDL2 (the official Mac app, made with Xcode) would
    // take a driver of its own for an "sdl2" it doesn't have, and read these
    // binds by its numbers: on a Mac, mfi, whose binds are written in its
    // numbers instead (mfiBind()); elsewhere its own, named where it is
    // udev's (joypadName()), the binds as they are.
    const Joypad joypad = joypadFor(launch.joypads);
    const QString joypadDriver = joypadName(joypad, launch.joypads);
    if (!joypadDriver.isEmpty())
        set("input_joypad_driver", joypadDriver);
    set("input_autodetect_enable", on(false));
    for (int p = 1; p <= controllers::kPlayers; ++p) {
        QList<std::pair<QByteArray, QString>> binds;
        const auto add = [&binds](const auto &list) {
            for (const auto &[name, value] : list)
                binds.append({ QByteArray(name), QString::fromLatin1(value) });
        };
        const bool panel = launch.panels.value(p - 1);
        if (panel && panelsPlay(launch))
            add(kArcadePanel);
        else if (panel)
            add(kArcadePanelClassic);
        else {
            add(kStandardGamepad);
            add(kStickAsJoystick);
        }
        if (withArcade(launch, p - 1))
            binds = arcadeBinds(binds, launch.arcade.value(p - 1), launch.coreKind == Core::Tad);
        else if (!panel && !launch.manyButtons && launch.netplay != Launch::Netplay::None && panelsPlay(launch)) {
            QStringList classic;
            for (const char *bind : kClassicOnPanel)
                classic << QString::fromLatin1(bind);
            binds = arcadeBinds(binds, classic, false);
        }
        if (joypad == Joypad::Mfi) {
            for (auto &bind : binds)
                bind.second = mfiBind(bind.second);
        }
        const QByteArray player = QByteArray("input_player") + QByteArray::number(p) + '_';
        for (const auto &[name, value] : std::as_const(binds))
            set((player + name).constData(), value);
    }
    // A keyboard's keys for players 1 to 4 as MAME has them
    // (controllers::arcadeKeysRetroArch(): player 1 the arrows, Left Ctrl,
    // Left Alt, Space, Left Shift, Z, X, C and V, Coin 5 and Start 1; player
    // 2 R F D G, A S Q W E, 6 and 2; player 3 I K J L, Right Ctrl, Right
    // Shift, Enter, 7 and 3; player 4 the keypad's 8 2 4 6, 0 . Enter, 8 and
    // 4), as the Arcade screen takes COIN, so that a game plays with the same
    // keys in every engine. Each Button goes on the RetroPad button its port's
    // type reads as it: the 6-Button Panel's (kArcadeSlots, panelPort());
    // FinalBurn Neo's Classic types', by number (kNumberedSlots), or for a
    // game of five buttons or more on the panel's rows, where Classic puts a
    // fighter's punches and kicks; TAD reComp's by number. Every other key of
    // the player's none (RetroArch's own for player 1, Z X A S Q W, Enter and
    // Right Shift, are other players' here).
    static constexpr const char *kRetroPadKeys[] = { "up", "down", "left", "right", "a", "b", "x", "y",
                                                     "l", "r", "l2", "r2", "l3", "r3", "select", "start" };
    for (int p = 1; p <= controllers::kKeyPlayers; ++p) {
        const QStringList keys = controllers::arcadeKeysRetroArch(p);
        const char *const *keySlots = launch.coreKind == Core::Tad                          ? kNumberedSlots
                                   : panelPort(launch, p - 1) || launch.manyButtons ? kArcadeSlots
                                                                                    : kNumberedSlots;
        QHash<QByteArray, QString> bound;
        for (int d = 0; d < 4; ++d)
            bound.insert(QByteArray(kRetroPadKeys[d]), keys.value(d));
        for (int i = 0; i < controllers::kArcadeInputs; ++i)
            bound.insert(QByteArray(keySlots[i]), keys.value(4 + i));
        const QByteArray player = QByteArray("input_player") + QByteArray::number(p) + '_';
        for (const char *name : kRetroPadKeys) {
            const QString key = bound.value(QByteArray(name));
            set((player + name).constData(), key.isEmpty() ? QStringLiteral("nul") : key);
        }
    }
    // FinalBurn Neo's remap file, written with this config (remapText()):
    // loaded without a word over the game, and never written back.
    set("input_remapping_directory", launch.remapDir);
    set("auto_remaps_enable", on(true));
    set("input_remap_sort_by_controller_enable", on(false));
    set("remap_save_on_exit", on(false));
    set("notification_show_remap_load", on(false));
    // Coin and Start together, or Esc, at once: MAME's way out.
    set("input_quit_gamepad_combo", QStringLiteral("4"));
    set("input_menu_toggle_gamepad_combo", QStringLiteral("0"));
    set("input_exit_emulator", QStringLiteral("escape"));
    set("quit_press_twice", on(false));
    // Each player's pad preferred for them (1), not kept (2): a pad RetroArch
    // doesn't match to its player (by vendor and product where its SDL reads
    // them, else by name) takes the first port free, where kept that
    // player's port would stay empty waiting for it. One it matches goes to
    // its player either way. None on mfi, which names every pad alike
    // ("mFi Controller") without a vendor or a product: the players have the
    // pads in the order macOS gives them.
    for (int p = 0; p < launch.pads.size() && joypad != Joypad::Mfi; ++p) {
        if (launch.pads.at(p).isEmpty())
            continue;
        const QByteArray player = QByteArray("input_player") + QByteArray::number(p + 1);
        set((player + "_device_reservation_type").constData(), QStringLiteral("1"));
        set((player + "_reserved_device").constData(), launch.pads.at(p));
    }
    // RetroArch's hotkeys on the keyboard, but for Esc's way out (above) and
    // the menu's F1: none. Its defaults are live in a game, with no key to
    // hold for them, and many are keys a game plays with on MAME's keyboard
    // layout (Space fast-forwards, P pauses, R rewinds, H resets, F leaves
    // full screen, F2 and F4 save and load a state, F3 shows the frame rate
    // Show Stats sets). F1 is none of a game's, and its menu is where a
    // game's core options are (a TAD reComp game's DIP switches).
    for (const char *hotkey : kHotkeysOff)
        set((QByteArray("input_") + hotkey).constData(), QStringLiteral("nul"));
    set("system_directory", launch.systemDir);
    set("savefile_directory", launch.saveDir);
    set("savestate_directory", launch.stateDir);
    set("rgui_config_directory", launch.configDir);
    set("libretro_log_level", QStringLiteral("1"));
    // RetroArch's own records of what was played: its history list, and how
    // long each game ran. OSD/OS keeps both itself (Recently Played, play
    // time), so they are not written to the card at every game, the second
    // of them outside OSD/OS's folder (~/.config/retroarch/playlists/logs).
    set("history_list_enable", on(false));
    set("content_runtime_log", on(false));
    set("content_runtime_log_aggregate", on(false));
    // The credits bought, put in by OSD/OS once the game runs: player 1's
    // network RetroPad, on this machine's UDP port (coinPort), else none.
    set("network_remote_enable", on(launch.coinPort != 0));
    if (launch.coinPort != 0) {
        set("network_remote_enable_user_p1", on(true));
        set("network_remote_base_port", QString::number(launch.coinPort));
    }

    set("cheevos_enable", on(achievements));
    if (achievements) {
        set("cheevos_username", launch.achievementsUser);
        set("cheevos_token", launch.achievementsToken);
        set("cheevos_password", swapping ? launch.achievementsPassword : QString());
        // RetroAchievements' leaderboards take only hardcore's scores.
        set("cheevos_hardcore_mode_enable", on(true));
    }

    if (launch.netplay != Launch::Netplay::None) {
        // The core's options both machines play with alike, from OSD/OS's
        // own file alone (netplayOptionsText()): not this machine's, nor a
        // game's or a folder's own over them.
        set("global_core_options", on(true));
        set("core_options_path", netplayOptionsPath(launch.configDir));
        set("game_specific_options", on(false));
        set("netplay_nickname", launch.nickname);
        set("netplay_start_as_spectator", on(false));
        // The game's password, where it has one: the one a host asks of the
        // machines joining (RetroArch says so in the lobby and to a LAN
        // query), or the one typed for a room, which OSD/OS's own RetroArch
        // sends as the host asks for it (scripts/retroarch-fixes.patch);
        // a stock RetroArch asks on its own screen. None written without
        // one, so that a game is hosted open. The config goes after the
        // game (RetroAchievementsAccount::takeRun()).
        if (!launch.password.isEmpty())
            set("netplay_password", launch.password);
        // The game's ports this machine's players take, asked for by number
        // (its player 1 the first of them); none asked for leaves RetroArch
        // to its own, one port, the first free.
        for (int p = 1; p <= kMostPorts; ++p) {
            const QByteArray key = QByteArray("netplay_request_device_p") + QByteArray::number(p);
            set(key.constData(), on(launch.ports > 0 && p >= launch.portsFrom && p < launch.portsFrom + launch.ports));
        }
        // How the machines of a game keep together. RetroArch's own way
        // has each play every frame the moment its own buttons are read, on
        // a guess of the others', and, when theirs come a moment later and
        // differ, go back and play those frames again with the frame it is
        // on: twice the work or more at every press on another machine, and
        // more for each machine in the game. A PC has the time; a Raspberry
        // Pi 4 doesn't: its picture skipped and its sound broke up, it fell
        // behind, and the others were held back for it. Measured with a
        // core that counts the frames it runs again, six machines of mixed
        // speeds, 18 s: 1440 frames came late and 261 gaps were longer than
        // 60 ms; with a frame of input latency 252 and 9; with the machines
        // following their host 57 and none.
        //  - On the local network the machines follow their host (LanSync::
        //    Follow, netplay_require_slaves): the host alone plays the game,
        //    each machine joining sends it its buttons and plays the frames
        //    it sends back, so nothing is guessed and nothing played twice,
        //    and a slow machine or a poor link is its own to bear, never
        //    the others'. A joining player's buttons answer a few frames
        //    later than the host's, and a tap shorter than a frame or two
        //    can be lost on a link that delivers in bursts.
        //  - Or they play ahead (LanSync::Predict), for fast machines and a
        //    game where every frame of a button counts: with a frame of
        //    input latency for all, so that most presses are there before
        //    the frame they belong to is played, and up to three more for a
        //    machine that still can't play its frames again in time
        //    (RetroArch measures that itself, netplay_frontend.c's
        //    input_latency_frames).
        //  - Online, where any RetroArch joins over a link of many frames'
        //    delay: two frames of latency to start with where OSD/OS hosts,
        //    so that a remote press of up to two frames' delay is there before
        //    its frame is played rather than played again over three to nine
        //    frames, which a Pi 4 can't; and up to four more for a machine
        //    that can't keep up. A room of the lobby joined plays with its
        //    host's, as RetroArch hands them on.
        // A host's are the game's: RetroArch hands them to every machine
        // that joins.
        const bool lan = launch.netplay == Launch::Netplay::LanHost || launch.netplay == Launch::Netplay::LanJoin;
        const bool follow = lan && launch.lanSync == Launch::LanSync::Follow;
        set("netplay_allow_slaves", on(true));
        set("netplay_require_slaves", on(follow));
        // Show Ping: each peer's ping on the screen, to tell how the link
        // plays.
        set("netplay_ping_show", on(launch.pingShown));
        set("netplay_input_latency_frames_min",
            QString::number(lan && !follow                       ? kLanInputLatencyFrames
                            : launch.netplay == Launch::Netplay::Host ? kOnlineHostInputLatencyFrames
                                                                      : 0));
        set("netplay_input_latency_frames_range",
            QString::number(follow ? 0 : lan ? kLanInputLatencyRange : kOnlineInputLatencyRange));
    }
    if (launch.netplay == Launch::Netplay::Host) {
        // In the lobby, through a relay: a home connection takes no calls.
        // And no port asked of the router (UPnP) for the internet to call
        // in on: OSD/OS hosts online through a relay alone, and RetroArch
        // 1.20 only tries that unrelayed, so this is the line that keeps it
        // so whatever a RetroArch's own default.
        set("netplay_public_announce", on(true));
        set("netplay_use_mitm_server", on(true));
        set("netplay_mitm_server", launch.relay.isEmpty() ? QStringLiteral("nyc") : launch.relay);
        set("netplay_nat_traversal", on(false));
    } else if (launch.netplay == Launch::Netplay::LanHost) {
        // On the local network alone, straight: a host that isn't relayed
        // answers the queries made there (readLanAnswer()). Not in the
        // lobby, and no port opened on the router for the internet.
        set("netplay_public_announce", on(false));
        set("netplay_use_mitm_server", on(false));
        set("netplay_nat_traversal", on(false));
    }
    if (launch.stats != Stats::Off) {
        // Show Stats: RetroArch's frame rate, over a second's frames (its
        // own is 256), and in OSD/OS's own RetroArch the machine's state
        // after it (kSystemShowKey), which any other RetroArch ignores.
        set("fps_show", on(true));
        set("fps_update_interval", QStringLiteral("60"));
        if (launch.stats == Stats::System)
            set(kSystemShowKey, on(true));
        // With its widgets, RetroArch draws that text in a box at the top
        // right, against the screen's edge, where a CRT's overscan hides it;
        // without them as its message text, where video_message_pos puts
        // it. So played alone without RetroAchievements: no widgets, the
        // text top left, a twentieth of the screen in from its edges, a
        // fifteenth of its lines high and no more than a thirty-sixth of its
        // width, so that its longest line (the frame rate and the machine's
        // state, some 57 letters) fits across: 16 at 720x240, 20 at 720x480,
        // 48 at most, 12 at least. Online, on the local network or with
        // RetroAchievements the widgets stay, for the ping, the players
        // coming and going and the achievements, which RetroArch draws only
        // with them, and the frame rate is in their box.
        const QSize screen = launch.modeSize.isEmpty() ? launch.screenSize : launch.modeSize;
        if (launch.netplay == Launch::Netplay::None && !achievements) {
            set("menu_enable_widgets", on(false));
            set("video_font_enable", on(true));
            set("video_message_pos_x", QStringLiteral("0.05"));
            if (screen.height() > 0 && screen.width() > 0) {
                const int size = std::clamp(std::min((screen.height() + 7) / 15, screen.width() / 36), 12, 48);
                set("video_font_size", QString::number(size));
                // Its baseline, from the bottom: the text's top a twentieth
                // down.
                set("video_message_pos_y", QString::number(0.95 - double(size) / screen.height(), 'f', 3));
            } else {
                set("video_message_pos_y", QStringLiteral("0.88"));
            }
        }
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString passwordProblem(const QString &password) {
    if (password.contains(QLatin1Char('"')))
        return QStringLiteral("A password can't have a \" in it: RetroArch can't take one");
    if (password.contains(QLatin1Char('\n')) || password.contains(QLatin1Char('\r')))
        return QStringLiteral("A password is one line");
    return QString();
}

Stats statsOf(const QString &value) {
    if (value == QLatin1String("FPS"))
        return Stats::Fps;
    if (value == QLatin1String("FPS + System"))
        return Stats::System;
    return Stats::Off;
}

double kernelRefresh(const modetest::ModeLine &mode) {
    if (mode.htotal <= 0 || mode.vtotal <= 0)
        return 0;
    return std::floor(mode.clockMHz * 1000.0 + 0.5) * 1000.0 / mode.htotal / mode.vtotal;
}

QString ownModeConfigText(double rate, double aspect, bool fill) {
    QStringList lines{ QStringLiteral("# Written by OSD/OS for a game on a video mode of its own, over retroarch.cfg: "
                                      "what is changed here is lost at the next.") };
    const auto set = [&lines](const char *key, const QString &value) { lines << configLine(key, value); };
    // The mode OSD/OS set, as RetroArch finds it: no size of its own asked
    // for, no other refresh rate looked for, no CRT SwitchRes.
    set("video_fullscreen_x", QStringLiteral("0"));
    set("video_fullscreen_y", QStringLiteral("0"));
    set("video_autoswitch_refresh_rate", QStringLiteral("3"));
    set("crt_switch_resolution", QStringLiteral("0"));
    // A frame of the game's for each of the screen's, which are as many a
    // second now: nothing of its time or its sound is stretched.
    set("video_refresh_rate", QString::number(rate, 'f', 6));
    set("video_vsync", onOff(true));
    set("vrr_runloop_enable", onOff(false));
    // The game's pixels as they are, its lines one for one.
    set("video_smooth", onOff(false));
    set("video_aspect_ratio_auto", onOff(false));
    if (fill) {
        set("aspect_ratio_index", QStringLiteral("24"));
        set("video_scale_integer", onOff(false));
    } else {
        set("aspect_ratio_index", QStringLiteral("20"));
        set("video_aspect_ratio", QString::number(aspect, 'f', 6));
        set("video_scale_integer", onOff(true));
        set("video_scale_integer_axis", QStringLiteral("0"));
        set("video_scale_integer_scaling", QStringLiteral("0"));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

// A core's name for RetroArch, which names its remap and options folders.
static QLatin1String nameOf(Core core) {
    return core == Core::Lan ? kLanCoreName : core == Core::Tad ? kTadCoreName : kCoreName;
}

QString coreRemapPath(const QString &remapDir, Core core) {
    const QLatin1String name = nameOf(core);
    return remapDir + QLatin1Char('/') + name + QLatin1Char('/') + name + QStringLiteral(".rmp");
}

QString remapText(const Launch &launch) {
    // TAD reComp's core has the RetroPad alone: nothing to choose. Nor are
    // the types OSD/OS's under a file of the user's own (ownTypes()).
    if (launch.coreKind == Core::Tad || !ownTypes(launch))
        return QString();
    QStringList lines;
    const auto port = [&lines](int p) {
        lines << configLine(QByteArray("input_libretro_device_p" + QByteArray::number(p)).constData(),
                            QString::number(k6ButtonPanel));
    };
    if (hosts(launch.netplay)) {
        // RetroArch gives the machines joining the host's types, and a
        // machine's players find their pads only among ports of one kind:
        // every port the panel's, or none.
        if (launch.layout == Launch::Layout::Panel) {
            for (int p = 1; p <= kMostPorts; ++p)
                port(p);
        }
    } else if (launch.netplay == Launch::Netplay::None) {
        for (int p = 0; p < launch.panels.size() && p < controllers::kPlayers; ++p) {
            if (onPanel(launch, p))
                port(p + 1);
        }
    }
    if (lines.isEmpty())
        return QString();
    lines.prepend(QString(kOwnRemap) + QLatin1String(" for each FinalBurn Neo game: what is changed here is lost at the next."));
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

bool ownsRemap(const QString &path, QString *text) {
    if (text)
        text->clear();
    QFile file(path);
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly))
        return false;
    // Its first line, or all of it where what it holds is asked for: a remap
    // file is a few lines.
    const QString read = QString::fromUtf8(text ? file.readAll() : file.readLine());
    if (!read.startsWith(kOwnRemap))
        return false;
    if (text)
        *text = read;
    return true;
}

// A file of the core's in folder, named for the game (the content's name, to
// its last dot, as RetroArch cuts it), for its folder (the content's
// folder's name) and for the core (its name), with extension.
static QStringList perGamePaths(const QString &folder, Core core, const QString &content, const QString &extension) {
    const QFileInfo info(content);
    const QString dir = folder + QLatin1Char('/') + nameOf(core) + QLatin1Char('/');
    return { dir + info.completeBaseName() + extension, dir + info.dir().dirName() + extension,
             dir + nameOf(core) + extension };
}

QStringList remapPaths(const QString &remapDir, Core core, const QString &content) {
    return perGamePaths(remapDir, core, content, QStringLiteral(".rmp"));
}

QString userRemap(const QString &remapDir, Core core, const QString &content) {
    for (const QString &path : remapPaths(remapDir, core, content)) {
        if (QFileInfo(path).isFile())
            return ownsRemap(path) ? QString() : path;
    }
    return QString();
}

QStringList overridePaths(const QString &configDir, Core core, const QString &content) {
    QStringList paths = perGamePaths(configDir, core, content, QStringLiteral(".cfg"));
    // The core's first: each laid over the one before.
    std::reverse(paths.begin(), paths.end());
    return paths;
}

bool overridesInput(const QString &text) {
    for (const QString &line : text.split(QLatin1Char('\n'))) {
        const QString key = line.section(QLatin1Char('='), 0, 0).trimmed();
        if (line.contains(QLatin1Char('=')) && !key.startsWith(QLatin1Char('#'))
            && (key.startsWith(QLatin1String("input_")) || key == QLatin1String("auto_remaps_enable")))
            return true;
    }
    return false;
}

QString coreOptionsPath(const QString &configDir) {
    return configDir + QLatin1Char('/') + kCoreName + QLatin1Char('/') + kCoreName + QStringLiteral(".opt");
}

QStringList ownOptionsPaths(const QString &configDir, const QString &content) {
    const QFileInfo info(content);
    const QString dir = configDir + QLatin1Char('/') + kCoreName + QLatin1Char('/');
    return {dir + info.completeBaseName() + QStringLiteral(".opt"), dir + info.dir().dirName() + QStringLiteral(".opt")};
}

QString withHardcoreOptions(const QString &text) {
    // Of the core options RetroArch's hardcore mode disallows for FinalBurn
    // Neo (cheevos.c), the one its defaults set: patched sets allowed. A
    // cheat turned on is disallowed too, but none is unless the user turns
    // it on, and RetroArch says so on its screen then.
    static const struct { const char *key; const char *value; } wanted[] = {
        { "fbneo-allow-patched-romsets", "disabled" },
    };
    QString out = text;
    if (!out.isEmpty() && !out.endsWith(QLatin1Char('\n')))
        out += QLatin1Char('\n');
    // The last line is the "" after the final newline: a line added goes
    // before it, so the file still ends in one.
    QStringList lines = out.split(QLatin1Char('\n'));
    for (const auto &option : wanted) {
        const QLatin1String key(option.key);
        const QString line = configLine(option.key, QLatin1String(option.value));
        bool found = false;
        for (QString &existing : lines) {
            const QString trimmed = existing.trimmed();
            if (!trimmed.startsWith(key) || !trimmed.mid(key.size()).trimmed().startsWith(QLatin1Char('=')))
                continue;
            existing = line;
            found = true;
        }
        if (!found)
            lines.insert(lines.size() - 1, line);
    }
    return lines.join(QLatin1Char('\n'));
}

QString netplayOptionsPath(const QString &configDir) {
    return configDir + QStringLiteral("/netplay-options.cfg");
}

QString netplayOptionsText(const QString &userOptions, Core core) {
    QStringList lines{ QStringLiteral("# Written by OSD/OS for each game played over the network: what is changed here is lost at the next.") };
    // TAD reComp's are the board's DIP switches: none, so each at its default.
    if (core == Core::Tad)
        return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
    // FinalBurn Neo's defaults (its libretro retro_common.cpp) for each of
    // its options that changes how a game runs, high scores and patched sets
    // aside. A plain RetroArch's host plays with these unless its user
    // changed them; FinalBurn Neo turns its high scores off over the network
    // anyway.
    static const struct { const char *key; const char *value; } alike[] = {
        { "fbneo-force-60hz", "disabled" },
        { "fbneo-resolution", "640x480" },
        { "fbneo-fixed-frameskip", "0" },
        { "fbneo-frameskip-type", "disabled" },
        { "fbneo-frameskip-manual-threshold", "33" },
        { "fbneo-cpu-speed-adjust", "100%" },
        { "fbneo-diagnostic-input", "Hold Start" },
        { "fbneo-hiscores", "disabled" },
        { "fbneo-allow-patched-romsets", "disabled" },
        { "fbneo-samplerate", "48000" },
        { "fbneo-sample-interpolation", "4-point 3rd order" },
        { "fbneo-fm-interpolation", "4-point 3rd order" },
        { "fbneo-lowpass-filter", "disabled" },
        { "fbneo-analog-speed", "100%" },
        { "fbneo-socd", "3" },
        { "fbneo-cyclone", "disabled" },
        { "fbneo-neogeo-mode", "DIPSWITCH" },
        { "fbneo-memcard-mode", "disabled" },
    };
    static const char *const picture[] = {
        "fbneo-allow-depth-32",
        "fbneo-vertical-mode",
        "fbneo-lightgun-crosshair-emulation",
    };
    static const QRegularExpression option(QStringLiteral("^\\s*([^\\s=]+)\\s*=\\s*\"([^\"]*)\""));
    QHash<QString, QString> user;
    for (const QString &line : userOptions.split(QLatin1Char('\n'))) {
        const QRegularExpressionMatch match = option.match(line);
        if (match.hasMatch())
            user.insert(match.captured(1), match.captured(2));
    }
    for (const char *key : picture) {
        const auto value = user.constFind(QLatin1String(key));
        if (value != user.cend())
            lines << configLine(key, *value);
    }
    for (const auto &[key, value] : alike) {
        // Off on OSD/OS's own core (Libretro.h says why).
        const bool diagnosticOff = core == Core::Lan && QLatin1String(key) == QLatin1String("fbneo-diagnostic-input");
        lines << configLine(key, diagnosticOff ? QLatin1String("None") : QLatin1String(value));
    }
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QString coreInfoPath(const QString &infoDir, Core core) {
    return infoDir + QLatin1Char('/')
           + (core == Core::Lan ? kLanCoreInfoFile : core == Core::Tad ? kTadCoreInfoFile : kCoreInfoFile);
}

QString coreInfoText(Core core) {
    // Of libretro's own (libretro-core-info's fbneo_libretro.info, TAD
    // reComp's libretro/tadrecomp_libretro.info), the core's names and its
    // states: deterministic, the same on every machine, as netplay needs
    // them (and run-ahead). The LAN core's name in RetroArch's menus says
    // what it is built from.
    return QStringLiteral("# Written by OSD/OS for each game it starts: what is changed here is lost at the next.\n"
                          "display_name = \"%1\"\n"
                          "corename = \"%2\"\n"
                          "savestate = \"true\"\n"
                          "savestate_features = \"deterministic\"\n")
        .arg(core == Core::Lan   ? QStringLiteral("OSD/OS LAN Core (FinalBurn Neo)")
             : core == Core::Tad ? QStringLiteral("Arcade (TAD reComp)")
                                 : QStringLiteral("Arcade (FinalBurn Neo)"),
             nameOf(core));
}

QStringList arguments(const Launch &launch) {
    // The log only with -v: --log-file alone writes nothing. The paths in
    // the system's own separators: FinalBurn Neo finds the set's folder by
    // cutting the content's path at the last of them (its extract_directory,
    // PATH_DEFAULT_SLASH_C), a backslash on Windows, so a path given with
    // slashes there had it look in RetroArch's own folder ("None of those
    // archives was found in your paths").
    const auto native = [](const QString &path) { return QDir::toNativeSeparators(path); };
    QStringList args{ QStringLiteral("-L"), native(launch.core), QStringLiteral("--config"), native(launch.config),
                      QStringLiteral("--verbose"), QStringLiteral("--log-file=") + native(launch.log) };
    // On a video mode of the game's own: what that mode asks of RetroArch,
    // over the config.
    if (!launch.ownModeConfig.isEmpty())
        args << QStringLiteral("--appendconfig=") + native(launch.ownModeConfig);
    if (hosts(launch.netplay))
        args << QStringLiteral("--host");
    else if (launch.netplay == Launch::Netplay::Join || launch.netplay == Launch::Netplay::LanJoin)
        args << QStringLiteral("--connect") << launch.joinAddress;
    args << native(launch.content);
    return args;
}

std::optional<QString> netplayError(const QString &line) {
    static const QRegularExpression error(QStringLiteral("\\[ERROR\\] \\[Netplay\\] (.*)$"));
    const QRegularExpressionMatch match = error.match(line);
    if (!match.hasMatch())
        return std::nullopt;
    QString why = match.captured(1).trimmed();
    if (why.endsWith(QLatin1Char('.')))
        why.chop(1);
    return why;
}

QString netplayFailure(const QStringList &errors, bool hosting) {
    // netplay_frontend.c: a start that fails ends in init_netplay()'s
    // "Failed to initialize netplay", after the lines that say what did. A
    // host tries its port over IPv6, then IPv4, each miss logged ("Failed
    // to bind port"), so a miss alone ends nothing. Its other errors, a
    // client's wrong messages or a stall, leave the game on.
    static const auto among = [](const QString &why, const auto &ends) {
        return std::any_of(std::begin(ends), std::end(ends),
                           [&why](const char *end) { return why.contains(QLatin1String(end)); });
    };
    // What went wrong as netplay was set up, hosting or joining: the port,
    // the address, the relay, a core without the states it needs; the
    // sockets line follows the one that says why.
    static const char *const setup[] = { "Failed to bind port", "Failed to set a hosting address", "Failed to resolve host",
                                         "Failed to connect to relay server", "Failed to create a tunnel session",
                                         "Core does not support netplay", "Failed to set up netplay sockets" };
    // Joining alone: the host, reached or not, turns this machine away. A
    // host logs the same of a client it turns away, and plays on.
    static const char *const refused[] = { "Failed to connect to host", "Cannot connect", "Netplay host full",
                                           "banned from this host", "not running RetroArch", "Incorrect password",
                                           "too high for this host", "Failed to receive", "does not support netplay between" };
    QString telling;
    for (const QString &why : errors) {
        if (!hosting && among(why, refused))
            return why;
        if (why.contains(QLatin1String("Failed to initialize netplay")))
            return telling.isEmpty() ? why : telling;
        if (among(why, setup) && (telling.isEmpty() || !why.contains(QLatin1String("Failed to set up netplay sockets"))))
            telling = why;
    }
    return QString();
}

void NetplayLog::read(const QString &line) {
    // Netplay's own lines alone: a joiner's log is read for as long as its
    // game goes on, the core's and the drivers' lines among it.
    if (m_hostLeft || !m_failure.isEmpty() || !line.contains(QLatin1String("[Netplay]")))
        return;
    // netplay_frontend.c's: the handshake done (netplay_handshake_ready(),
    // MSG_CONNECTED_TO), and a connection that has ended (netplay_hangup(),
    // MSG_NETPLAY_CLIENT_HANGUP), the host's gone or it stalled out.
    if (!m_hosting && line.contains(QLatin1String("[Netplay] Connected to"))) {
        m_connected = true;
        return;
    }
    if (!m_hosting && line.contains(QLatin1String("[Netplay] Netplay disconnected"))) {
        if (m_connected)
            m_hostLeft = true;
        else
            m_failure = m_errors.isEmpty() ? QStringLiteral("Netplay disconnected") : m_errors.last();
        return;
    }
    // Connected, an error is the game's to get over, not a failure to join.
    if (m_connected)
        return;
    const std::optional<QString> error = netplayError(line);
    if (!error)
        return;
    m_errors << *error;
    m_failure = netplayFailure(m_errors, m_hosting);
}

void NetplaySummary::read(const QString &line) {
    const QString lower = line.toLower();
    if (line.contains(QLatin1String("[RCHEEVOS]")) || lower.contains(QLatin1String("hardcore"))) {
        m_achievementsSeen = m_achievementsSeen || line.contains(QLatin1String("[RCHEEVOS]"));
        // rc_client's "<name> logged in successfully", RetroArch's
        // "RetroAchievements: Logged in as ...".
        if (lower.contains(QLatin1String("logged in")) && !lower.contains(QLatin1String("not logged in")))
            m_signedIn = true;
        if (const std::optional<QString> failure = loginFailure(line))
            m_loginFailure = *failure;
        static const QRegularExpression paused(QStringLiteral("hardcore.*(paus|disabl|not allowed|not active|netplay)|"
                                                              "(paus|disabl)\\w* hardcore"),
                                               QRegularExpression::CaseInsensitiveOption);
        if (paused.match(line).hasMatch()) {
            QString said = line.section(QLatin1String("[RCHEEVOS]:"), -1).trimmed();
            if (said.size() > 100)
                said = said.left(99) + QChar(0x2026);
            if (!m_hardcore.contains(said) && m_hardcore.size() < 3)
                m_hardcore << said;
        }
        return;
    }
    if (!line.contains(QLatin1String("[Netplay]")))
        return;
    // netplay_announce_play_spectate(): a player in, with the ping the
    // handshake measured.
    static const QRegularExpression joined(QStringLiteral("\\[Netplay\\] (?:(.+) has|You have) joined (?:as player \\d+|with input devices .*?)"
                                                          "(?: \\(ping: (-?\\d+) ms\\))?\\s*$"));
    const QRegularExpressionMatch join = joined.match(line);
    if (join.hasMatch()) {
        // "You have joined": a machine joining, the ping its host's.
        QString who = join.captured(1).trimmed();
        if (who.isEmpty())
            who = QStringLiteral("the host");
        who = who.left(32);
        const QString ping = join.captured(2);
        m_peers << (ping.isEmpty() || ping.startsWith(QLatin1Char('-')) ? who : who + QLatin1Char(' ') + ping + QStringLiteral(" ms"));
        return;
    }
    if (isClientHangup(line) || line.contains(QLatin1String("[Netplay] Netplay disconnected")))
        ++m_left;
    if (lower.contains(QLatin1String("stall")))
        ++m_stalls;
    if (lower.contains(QLatin1String("catch")))
        ++m_catchUps;
    if (lower.contains(QLatin1String("savestate")) || lower.contains(QLatin1String("state load")))
        ++m_savestates;
    if (lower.contains(QLatin1String("crc")) && (lower.contains(QLatin1String("mismatch")) || lower.contains(QLatin1String("differ"))))
        ++m_crc;
    if (lower.contains(QLatin1String("desync")))
        ++m_desync;
    if (lower.contains(QLatin1String("paused")))
        ++m_paused;
    if (netplayError(line))
        ++m_errors;
}

QString NetplaySummary::text() const {
    QStringList parts;
    parts << QStringLiteral("peers: ") + (m_peers.isEmpty() ? QStringLiteral("none logged") : m_peers.join(QStringLiteral(", ")));
    parts << QStringLiteral("left %1").arg(m_left);
    parts << QStringLiteral("stalls %1, catch-ups %2, savestates %3, CRC mismatches %4, desyncs %5, pauses %6, netplay errors %7")
                 .arg(m_stalls).arg(m_catchUps).arg(m_savestates).arg(m_crc).arg(m_desync).arg(m_paused).arg(m_errors);
    QString achievements = QStringLiteral("achievements: ");
    if (!m_achievementsSeen && m_hardcore.isEmpty())
        achievements += QStringLiteral("nothing logged");
    else if (m_signedIn)
        achievements += QStringLiteral("signed in");
    else if (!m_loginFailure.isEmpty())
        achievements += QStringLiteral("not signed in (") + m_loginFailure + QLatin1Char(')');
    else
        achievements += QStringLiteral("no sign-in logged");
    for (const QString &said : m_hardcore)
        achievements += QStringLiteral(", \"") + said + QLatin1Char('"');
    parts << achievements;
    return parts.join(QStringLiteral("; "));
}

Run readLog(const QString &path, bool hosting, Core core) {
    Run run;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return run;
    static const QRegularExpression rom(QStringLiteral("\\[FBNeo\\] ROM at index \\d+ with name (\\S+) and CRC"));
    NetplayLog netplay(hosting);
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine();
        run.logged = true;
        if (line.contains(QLatin1String(startedLine(core)))) {
            run.started = true;
            continue;
        }
        static const QLatin1String coreError("[libretro ERROR]");
        if (const qsizetype at = line.indexOf(coreError); at >= 0)
            run.coreError = line.mid(at + coreError.size()).trimmed();
        const QRegularExpressionMatch missing = rom.match(line);
        if (missing.hasMatch()) {
            if (!run.missing.contains(missing.captured(1)))
                run.missing << missing.captured(1);
            continue;
        }
        if (const std::optional<QString> failure = loginFailure(line))
            run.loginFailure = *failure;
        run.netplay.read(line);
        netplay.read(line);
        if (line.contains(QLatin1String("[ERROR]")))
            run.error = line.section(QLatin1String("[ERROR]"), 1).trimmed();
    }
    run.netplayFailure = netplay.failure();
    run.hostLeft = netplay.hostLeft();
    return run;
}

bool loginRefused(const QString &failure) {
    // RetroAchievements' own words for its invalid_credentials and
    // expired_token answers ("Invalid user/token combination.", "Invalid
    // User/Password combination. Please try again", "The access token has
    // expired"), which rcheevos passes on as they are.
    static const QRegularExpression refused(QStringLiteral("invalid|expired|password|token|credential"),
                                            QRegularExpression::CaseInsensitiveOption);
    return refused.match(failure).hasMatch();
}

QString savedToken(const QString &configPath) {
    QFile file(configPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    static const QRegularExpression token(QStringLiteral("^\\s*cheevos_token\\s*=\\s*\"([^\"]*)\""));
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QRegularExpressionMatch match = token.match(in.readLine());
        if (match.hasMatch())
            return match.captured(1);
    }
    return QString();
}

QString signInConfigText(const SignIn &signIn) {
    QStringList lines{ QStringLiteral("# Written by OSD/OS to check a RetroAchievements sign-in, and removed after it.") };
    const auto set = [&lines](const char *key, const QString &value) { lines << configLine(key, value); };
    // Saved on exit for the token, as after a game; and ended, not left in
    // its menu with its dummy core, as the core ends it should nothing else.
    set("config_save_on_exit", onOff(true));
    set("load_dummy_on_core_shutdown", onOff(false));
    // Nothing drawn, heard or read: the menus keep the screen and the pads.
    set("video_driver", QStringLiteral("null"));
    set("audio_driver", QStringLiteral("null"));
    set("audio_enable", onOff(false));
    set("input_driver", QStringLiteral("null"));
    set("input_joypad_driver", QStringLiteral("null"));
    set("menu_driver", QStringLiteral("rgui"));
    set("pause_nonactive", onOff(false));
    set("ui_companion_enable", onOff(false));
    set("system_directory", signIn.dir);
    set("savefile_directory", signIn.dir);
    set("savestate_directory", signIn.dir);
    set("cheevos_enable", onOff(true));
    set("cheevos_username", signIn.user);
    set("cheevos_password", signIn.password);
    set("cheevos_token", QString());
    set("cheevos_hardcore_mode_enable", onOff(false));
    return lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

QStringList signInArguments(const SignIn &signIn) {
    return { QStringLiteral("-L"), signIn.core, QStringLiteral("--config"), signIn.config,
             QStringLiteral("--verbose"), signIn.content };
}

SignInLine readSignInLine(const QString &line, QString *failure) {
    // rcheevos' "<user> logged in successfully" and RetroArch's "RetroAchievements
    // login failed: <why>", under its [RCHEEVOS] tag; its words for a server
    // that didn't answer, which leave the password to try at the next game.
    if (!line.contains(QLatin1String("[RCHEEVOS]")))
        return SignInLine::None;
    if (line.contains(QLatin1String(" logged in successfully")))
        return SignInLine::SignedIn;
    if (const std::optional<QString> why = loginFailure(line)) {
        if (failure)
            *failure = *why;
        return loginRefused(*why) ? SignInLine::Failed : SignInLine::Unreachable;
    }
    if (line.contains(QLatin1String("Unable to communicate with RetroAchievements server")))
        return SignInLine::Unreachable;
    return SignInLine::None;
}

QList<Room> readWholeLobby(const QByteArray &json) {
    QList<Room> rooms;
    const QJsonArray list = QJsonDocument::fromJson(json).array();
    static const QRegularExpression code(QStringLiteral("^[a-z]{2}$"));
    static const QRegularExpression crc(QStringLiteral("^[0-9A-Fa-f]{8}$"));
    static const QRegularExpression stamp(QStringLiteral("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}"));
    // The newest first, kMostRooms at most: only those made into rooms.
    QList<std::pair<int, QJsonObject>> entries;
    for (const QJsonValue &entry : list) {
        const QJsonObject fields = entry.toObject().value(QLatin1String("fields")).toObject();
        if (!fields.isEmpty())
            entries.append({ fields.value(QLatin1String("id")).toInt(), fields });
    }
    const auto newer = [](const std::pair<int, QJsonObject> &a, const std::pair<int, QJsonObject> &b) {
        return a.first > b.first;
    };
    if (entries.size() > kMostRooms) {
        std::nth_element(entries.begin(), entries.begin() + kMostRooms, entries.end(), newer);
        entries.resize(kMostRooms);
    }
    std::sort(entries.begin(), entries.end(), newer);
    for (const auto &entry : std::as_const(entries)) {
        const QJsonObject &fields = entry.second;
        const auto text = [&fields](const char *key) { return fields.value(QLatin1String(key)).toString(); };
        Room room;
        room.id = entry.first;
        room.rom = cleaned(text("game_name"), 64);
        room.game = setOf(text("game_name"));
        if (crc.match(text("game_crc")).hasMatch())
            room.crc = text("game_crc").toUpper();
        room.core = cleaned(text("core_name"), 32);
        room.coreVersion = cleaned(text("core_version"), 32);
        room.subsystem = cleaned(text("subsystem_name"), 32);
        if (room.subsystem == QLatin1String("N/A"))
            room.subsystem.clear();
        room.retroarch = cleaned(text("retroarch_version"), 16);
        room.frontend = cleaned(text("frontend"), 32);
        room.host = cleaned(text("username"), 32);
        room.country = text("country").toLower();
        if (!code.match(room.country).hasMatch())
            room.country.clear();
        if (stamp.match(text("created")).hasMatch())
            room.created = QDateTime::fromString(text("created").left(19) + QLatin1Char('Z'), Qt::ISODate);
        room.players = std::max(-1, fields.value(QLatin1String("player_count")).toInt(-1));
        room.spectators = std::max(-1, fields.value(QLatin1String("spectator_count")).toInt(-1));
        room.password = fields.value(QLatin1String("has_password")).toBool();
        room.spectatePassword = fields.value(QLatin1String("has_spectate_password")).toBool();
        // As RetroArch's menu reads them: connectable unless it says not.
        room.connectable = fields.value(QLatin1String("connectable")).toBool(true);
        // Relayed (host_method 3, MITM): through the relay, its session the
        // lobby's; else straight to the host.
        if (fields.value(QLatin1String("host_method")).toInt() == 3) {
            room.joinAddress = joinAddressOf(text("mitm_ip"), fields.value(QLatin1String("mitm_port")).toInt(),
                                             text("mitm_session"));
            room.relay = relayName(text("mitm_ip"));
        } else {
            room.joinAddress = joinAddressOf(text("ip"), fields.value(QLatin1String("port")).toInt(), QString());
            // Straight to an address inside a network (the host's own, or
            // one the lobby was told): not one anyone is sent to from a
            // public list. A relayed room is joined at its relay.
            if (!room.joinAddress.isEmpty() && !isPublicAddress(text("ip"))) {
                room.joinAddress.clear();
                room.insideAddress = true;
            }
        }
        room.joinable = (room.core == kCoreName || room.core == kTadCoreName) && room.connectable
                        && fields.value(QLatin1String("is_retroarch")).toBool(true)
                        && QVersionNumber::fromString(text("retroarch_version")) >= kOldestRetroArch
                        && !room.game.isEmpty() && !room.joinAddress.isEmpty();
        rooms << room;
    }
    return rooms;
}

QList<Room> readLobby(const QByteArray &json) {
    QList<Room> rooms = readWholeLobby(json);
    rooms.erase(std::remove_if(rooms.begin(), rooms.end(), [](const Room &room) { return !room.joinable; }),
                rooms.end());
    return rooms;
}

QByteArray lanQuery() {
    // Its DISCOVERY_QUERY_MAGIC, sent big-endian.
    return QByteArrayLiteral("RANQ");
}

std::optional<Room> readLanAnswer(const QByteArray &packet, const QString &address) {
    // Its struct ad_packet: "RANS", the game's CRC, the port to join at and
    // the passwords it asks for (big-endian numbers), then each string in a
    // field of its own size, ended by a NUL within it: who hosts, the host's
    // system, the core and its version, RetroArch's version, the game's file
    // (without its extension) and the subsystem it plays in.
    if (packet.size() != kLanAnswerSize || !packet.startsWith("RANS"))
        return std::nullopt;
    const auto number = [&packet](int at) { return qFromBigEndian<quint32>(packet.constData() + at); };
    int at = 16;
    const auto text = [&packet, &at](int size) {
        QByteArray field = packet.mid(at, size);
        at += size;
        if (const qsizetype end = field.indexOf('\0'); end >= 0)
            field.truncate(end);
        return QString::fromUtf8(field);
    };
    const QString host = text(32);
    const QString frontend = text(32);
    const QString core = text(32);
    const QString coreVersion = text(32);
    const QString retroarch = text(32);
    const QString content = text(256);
    const QString subsystem = text(256);
    Room room;
    room.rom = cleaned(content, 64);
    room.game = setOf(content);
    if (const quint32 crc = number(4))
        room.crc = QStringLiteral("%1").arg(crc, 8, 16, QLatin1Char('0')).toUpper();
    room.core = cleaned(core, 32);
    room.coreVersion = cleaned(coreVersion, 32);
    room.subsystem = cleaned(subsystem, 32);
    if (room.subsystem == QLatin1String("N/A"))
        room.subsystem.clear();
    room.retroarch = cleaned(retroarch, 16);
    room.frontend = cleaned(frontend, 32);
    room.host = cleaned(host, 32);
    const quint32 passwords = number(12);
    room.password = passwords & 1;
    room.spectatePassword = passwords & 2;
    room.joinAddress = joinAddressOf(address, static_cast<int>(number(8)), QString());
    // FinalBurn Neo, OSD/OS's LAN core (lanCorePath()) or TAD reComp.
    room.joinable = coreNamed(room.core) && !room.game.isEmpty()
                    && !room.joinAddress.isEmpty();
    return room;
}

bool isLanAddress(quint32 ipv4) {
    return (ipv4 & 0xFF000000) == 0x0A000000 || (ipv4 & 0xFFF00000) == 0xAC100000
           || (ipv4 & 0xFFFF0000) == 0xC0A80000;
}

bool isLanSender(const QHostAddress &address) {
    bool ipv4 = false;
    const quint32 number = address.toIPv4Address(&ipv4);
    return ipv4 && (isLanAddress(number) || address.isLoopback());
}

bool isPublicAddress(const QString &address) {
    QHostAddress ip;
    if (!ip.setAddress(address))
        return false;
    bool ipv4 = false;
    const quint32 number = ip.toIPv4Address(&ipv4);
    if (ipv4) {
        const quint32 first = number >> 24;
        return first != 0 && first != 127 && first < 224 && !isLanAddress(number)
               && (number & 0xFFFF0000) != 0xA9FE0000    // 169.254/16
               && (number & 0xFFC00000) != 0x64400000;   // 100.64/10
    }
    if (ip.protocol() != QAbstractSocket::IPv6Protocol)
        return false;
    const Q_IPV6ADDR bytes = ip.toIPv6Address();
    return !ip.isLoopback() && ip != QHostAddress(QHostAddress::AnyIPv6)
           && (bytes[0] & 0xFE) != 0xFC                               // fc00::/7
           && !(bytes[0] == 0xFE && (bytes[1] & 0xC0) == 0x80)        // fe80::/10
           && bytes[0] != 0xFF;                                       // ff00::/8
}

static_assert(kMostPorts == controllers::kPlayers, "a port for each player the menus have a controller for");

namespace {
// The claims' packets: a query for so many ports, an answer giving the
// first and how many, a release, and the host's layout, each a line of
// ASCII with its numbers or its word after it.
const char kClaimQueryHead[] = "OSDOS PORTS? ";
const char kClaimAnswerHead[] = "OSDOS PORTS ";
const char kClaimReleaseText[] = "OSDOS PORTS FREE";
const char kClaimLayoutHead[] = "OSDOS LAYOUT ";
const char kLayoutPanel[] = "panel";
const char kLayoutClassic[] = "classic";

// A number of at most two digits, least to most; nothing for anything else.
std::optional<int> number(const QByteArray &digits, int least, int most) {
    if (digits.isEmpty() || digits.size() > 2
        || !std::all_of(digits.cbegin(), digits.cend(), [](char c) { return c >= '0' && c <= '9'; }))
        return std::nullopt;
    const int n = digits.toInt();
    if (n < least || n > most)
        return std::nullopt;
    return n;
}

// What follows head in packet, split at its spaces; nothing for a packet
// that doesn't begin with head.
std::optional<QList<QByteArray>> wordsAfter(const QByteArray &packet, const char *head) {
    if (!packet.startsWith(head))
        return std::nullopt;
    return packet.mid(static_cast<qsizetype>(qstrlen(head))).split(' ');
}
} // namespace

int localPorts(const QStringList &guids) {
    int last = 0;
    for (int p = 0; p < guids.size() && p < kMostPorts; ++p) {
        if (!guids.at(p).isEmpty())
            last = p + 1;
    }
    return std::max(1, last);
}

QByteArray claimQuery(int players) {
    return QByteArray(kClaimQueryHead) + QByteArray::number(players);
}

QByteArray claimAnswer(const PortRange &ports) {
    return QByteArray(kClaimAnswerHead) + QByteArray::number(ports.first) + ' ' + QByteArray::number(ports.players);
}

QByteArray claimRelease() {
    return QByteArray(kClaimReleaseText);
}

std::optional<int> readClaimQuery(const QByteArray &packet) {
    const std::optional<QList<QByteArray>> words = wordsAfter(packet, kClaimQueryHead);
    if (!words || words->size() != 1)
        return std::nullopt;
    return number(words->first(), 1, kMostPorts);
}

std::optional<PortRange> readClaimAnswer(const QByteArray &packet) {
    const std::optional<QList<QByteArray>> words = wordsAfter(packet, kClaimAnswerHead);
    if (!words || words->size() != 2)
        return std::nullopt;
    const std::optional<int> first = number(words->at(0), 0, kMostPorts);
    const std::optional<int> players = number(words->at(1), 0, kMostPorts);
    // None as { 0, 0 }; else a run of ports within the six.
    if (!first || !players || (*first == 0) != (*players == 0) || *first + *players - 1 > kMostPorts)
        return std::nullopt;
    return PortRange{ *first, *players };
}

bool isClaimRelease(const QByteArray &packet) {
    return packet == kClaimReleaseText;
}

QByteArray claimLayout(Launch::Layout layout) {
    return QByteArray(kClaimLayoutHead) + (layout == Launch::Layout::Panel ? kLayoutPanel : kLayoutClassic);
}

std::optional<Launch::Layout> readClaimLayout(const QByteArray &packet) {
    const std::optional<QList<QByteArray>> words = wordsAfter(packet, kClaimLayoutHead);
    if (!words || words->size() != 1)
        return std::nullopt;
    if (words->first() == kLayoutPanel)
        return Launch::Layout::Panel;
    if (words->first() == kLayoutClassic)
        return Launch::Layout::Classic;
    return std::nullopt;
}

Launch::Layout hostLayout(const QList<bool> &panels, const QList<QStringList> &arcade, int players, bool lan) {
    // One machine takes one port fewer than the game's players at most (a
    // host leaves the machines joining one, and they find its own taken): up
    // to four players, three at most, as the panel's layout takes; five or
    // six may be four of one machine. A game whose players aren't known
    // keeps the panel: the host takes port 1 alone, and a machine joining is
    // given three ports at most (PortClaims::each()).
    if (players > kPanelPorts + 1)
        return Launch::Layout::Classic;
    // On the local network every machine joining is OSD/OS, told the layout
    // with its ports: the panel's, on which each machine's players play as
    // they do off line, by their own Game Buttons, panels and Engine's
    // (configText()), whatever the host's own players have.
    if (lan)
        return Launch::Layout::Panel;
    for (int p = 0; p < kMostPorts; ++p) {
        if (panels.value(p) || !arcade.value(p).isEmpty())
            return Launch::Layout::Panel;
    }
    return Launch::Layout::Classic;
}

QString hostAdvice(bool follow, board::Family family, bool overWifi) {
    if (!follow || (family != board::Family::Pi4 && !overWifi))
        return QString();
    return QStringLiteral("The fastest machine on a cable should host");
}

int swapchainImages(board::Family family, bool console, const QString &choice) {
    // RetroArch's DRM context (gfx/drivers_context/drm_ctx.c) flips without
    // waiting from three images on, and waits for each flip with two.
    if (!console || choice == QLatin1String("Three"))
        return 0;
    if (choice == QLatin1String("Two"))
        return 2;
    return family == board::Family::Pi5 ? 2 : 0;
}

SoundTuning soundTuning(board::Family family, const QString &choice) {
    if (choice == QLatin1String("RetroArch's"))
        return {};
    // RetroArch's resampler qualities (audio_resampler.h): 1 lowest, 2
    // lower, 3 normal, its default where it isn't built for NEON, as no
    // aarch64 build is (its sinc resampler's NEON code is arm32's).
    if (family == board::Family::Pi4)
        return { 0, 2 };
    return { 48, -1 };
}

QString relayForTimeZone(const QString &zone) {
    const QString area = zone.section(QLatin1Char('/'), 0, 0);
    const QString place = zone.section(QLatin1Char('/'), 1);
    // South America's zones (zone.tab's for its countries, and the older
    // names that link to them).
    static const QStringList southAmerica = {
        QStringLiteral("Argentina"), QStringLiteral("Buenos_Aires"), QStringLiteral("Catamarca"),
        QStringLiteral("Cordoba"), QStringLiteral("Jujuy"), QStringLiteral("Mendoza"), QStringLiteral("Rosario"),
        QStringLiteral("Sao_Paulo"), QStringLiteral("Araguaina"), QStringLiteral("Bahia"), QStringLiteral("Belem"),
        QStringLiteral("Boa_Vista"), QStringLiteral("Campo_Grande"), QStringLiteral("Cuiaba"),
        QStringLiteral("Eirunepe"), QStringLiteral("Fortaleza"), QStringLiteral("Maceio"), QStringLiteral("Manaus"),
        QStringLiteral("Noronha"), QStringLiteral("Porto_Velho"), QStringLiteral("Recife"),
        QStringLiteral("Rio_Branco"), QStringLiteral("Santarem"), QStringLiteral("Porto_Acre"),
        QStringLiteral("Santiago"), QStringLiteral("Punta_Arenas"), QStringLiteral("Lima"), QStringLiteral("Bogota"),
        QStringLiteral("Caracas"), QStringLiteral("La_Paz"), QStringLiteral("Asuncion"),
        QStringLiteral("Montevideo"), QStringLiteral("Guayaquil"), QStringLiteral("Cayenne"),
        QStringLiteral("Paramaribo"), QStringLiteral("Guyana") };
    if (area == QLatin1String("America"))
        return southAmerica.contains(place.section(QLatin1Char('/'), 0, 0)) ? QStringLiteral("saopaulo")
                                                                            : QStringLiteral("nyc");
    if (area == QLatin1String("Brazil") || area == QLatin1String("Chile")
        || zone == QLatin1String("Atlantic/Stanley") || zone == QLatin1String("Atlantic/South_Georgia")
        || zone == QLatin1String("Pacific/Easter") || zone == QLatin1String("Pacific/Galapagos"))
        return QStringLiteral("saopaulo");
    if (area == QLatin1String("US") || area == QLatin1String("Canada") || area == QLatin1String("Mexico")
        || zone == QLatin1String("Atlantic/Bermuda") || zone == QLatin1String("Pacific/Honolulu"))
        return QStringLiteral("nyc");
    if (area == QLatin1String("Europe") || area == QLatin1String("Africa") || area == QLatin1String("Atlantic")
        || area == QLatin1String("Arctic"))
        return QStringLiteral("madrid");
    if (zone == QLatin1String("Asia/Seoul") || zone == QLatin1String("Asia/Pyongyang")
        || zone == QLatin1String("Asia/Tokyo") || zone == QLatin1String("Japan") || zone == QLatin1String("ROK"))
        return QStringLiteral("chuncheon");
    if (area == QLatin1String("Asia") || area == QLatin1String("Australia") || area == QLatin1String("Pacific")
        || area == QLatin1String("Indian"))
        return QStringLiteral("singapore");
    return QStringLiteral("nyc");
}

std::optional<GameMode> gameMode(const QSize &screen, double refresh, bool tube, const QStringList &connectorModes) {
    static const QSize hd(1920, 1080);
    if (tube || screen.isEmpty())
        return std::nullopt;
    const bool bigger = screen.width() > hd.width() || screen.height() > hd.height();
    const bool slow = refresh > 0 && refresh < 49.0 && screen.height() >= 720;
    if (!bigger && !slow)
        return std::nullopt;
    // sysfs lists a mode as its size, an interlaced one with an "i" after.
    if (!connectorModes.contains(QStringLiteral("1920x1080")))
        return std::nullopt;
    return GameMode{ hd, 60 };
}

void PortClaims::reset(int own, int most, int each) {
    m_most = std::clamp(most, 1, kMostPorts);
    m_own = std::clamp(own, 0, m_most);
    m_each = std::clamp(each, 1, kMostPorts);
    m_claims.clear();
}

bool PortClaims::taken(int port) const {
    return port <= m_own || std::any_of(m_claims.cbegin(), m_claims.cend(), [port](const Claim &c) {
        return c.first <= port && port < c.first + c.players;
    });
}

PortRange PortClaims::claim(const QString &address, int players, qint64 now) {
    release(address);
    if (players < 1)
        return {};
    players = std::min(players, m_each);
    // The first run that takes them all; else the first free port and the
    // run after it.
    PortRange some;
    for (int first = m_own + 1; first <= m_most; ++first) {
        if (taken(first))
            continue;
        int run = 1;
        while (run < players && first + run <= m_most && !taken(first + run))
            ++run;
        if (run == players) {
            m_claims.append({ address, first, players, now, false });
            return { first, players };
        }
        if (some.first == 0)
            some = { first, run };
    }
    if (some.first > 0)
        m_claims.append({ address, some.first, some.players, now, false });
    return some;
}

void PortClaims::release(const QString &address) {
    m_claims.removeIf([&address](const Claim &c) { return c.address == address; });
}

QStringList PortClaims::expire(const QSet<QString> &connected, qint64 now, qint64 grace) {
    QStringList dropped;
    for (auto it = m_claims.begin(); it != m_claims.end();) {
        if (connected.contains(it->address)) {
            it->seen = true;
            ++it;
        } else if (it->seen || now - it->since >= grace) {
            // Gone since it was seen, or never come in the time it is given.
            dropped << it->address;
            it = m_claims.erase(it);
        } else {
            ++it;
        }
    }
    return dropped;
}

bool PortClaims::awaiting() const {
    return std::any_of(m_claims.cbegin(), m_claims.cend(), [](const Claim &c) { return !c.seen; });
}

QSet<QString> procNetPeers(const QByteArray &table, quint16 localPort) {
    // "sl local_address rem_address st ...": each address its hex number
    // (an IPv6 one four of them), as the machine holds it, then ":" and the
    // port's; st 01 is TCP_ESTABLISHED.
    const auto ipv4 = [](const QByteArray &hex) -> std::optional<quint32> {
        bool ok = false;
        const quint32 word = hex.toUInt(&ok, 16);
        if (!ok)
            return std::nullopt;
        // The address's bytes in network order in memory, read as a number
        // of this machine's order.
        return Q_BYTE_ORDER == Q_LITTLE_ENDIAN ? qbswap(word) : word;
    };
    QSet<QString> peers;
    for (const QByteArray &line : table.split('\n')) {
        const QList<QByteArray> fields = line.simplified().split(' ');
        if (fields.size() < 4 || fields.at(3) != "01")
            continue;
        const QList<QByteArray> local = fields.at(1).split(':');
        const QList<QByteArray> remote = fields.at(2).split(':');
        bool ok = false;
        if (local.size() != 2 || remote.size() != 2 || local.at(1).toUInt(&ok, 16) != localPort || !ok)
            continue;
        const QByteArray &address = remote.at(0);
        std::optional<quint32> number;
        if (address.size() == 8)
            number = ipv4(address);
        else if (address.size() == 32 && address.left(16) == "0000000000000000"
                 && (address.mid(16, 8) == "FFFF0000" || address.mid(16, 8) == "0000FFFF"))
            number = ipv4(address.mid(24, 8));
        if (number)
            peers.insert(QHostAddress(*number).toString());
    }
    return peers;
}

QSet<QString> netstatPeers(const QByteArray &output, quint16 localPort) {
    const QByteArray port = QByteArray::number(localPort);
    // An address and its port: "a.b.c.d:port", "[::ffff:a.b.c.d]:port", or
    // the BSDs' "a.b.c.d.port".
    const auto split = [](QByteArray endpoint) -> std::pair<QByteArray, QByteArray> {
        endpoint.replace('[', "").replace(']', "");
        qsizetype at = endpoint.lastIndexOf(':');
        if (at < 0 || endpoint.count('.') == 4)
            at = endpoint.lastIndexOf('.');
        if (at < 0)
            return {};
        QByteArray address = endpoint.left(at);
        if (address.startsWith("::ffff:"))
            address = address.mid(7);
        return { address, endpoint.mid(at + 1) };
    };
    QSet<QString> peers;
    for (const QByteArray &line : output.split('\n')) {
        const QList<QByteArray> fields = line.simplified().split(' ');
        if (!fields.contains("ESTABLISHED"))
            continue;
        for (qsizetype i = 0; i + 1 < fields.size(); ++i) {
            const auto [address, localOne] = split(fields.at(i));
            if (localOne != port)
                continue;
            const QHostAddress peer(QString::fromLatin1(split(fields.at(i + 1)).first));
            if (peer.protocol() == QAbstractSocket::IPv4Protocol)
                peers.insert(peer.toString());
            break;
        }
    }
    return peers;
}

bool isClientHangup(const QString &line) {
    return line.contains(QLatin1String("[Netplay]"))
           && (line.contains(QLatin1String("\" has disconnected"))
               || line.contains(QLatin1String("A netplay client has disconnected")));
}

CoreInfo loadCoreInfo(const QString &path, QString *error) {
    // As libretro.h declares it (RETRO_API_VERSION 1).
    struct SystemInfo {
        const char *library_name;
        const char *library_version;
        const char *valid_extensions;
        bool need_fullpath;
        bool block_extract;
    };
    QLibrary core(path);
    if (!core.load()) {
        if (error)
            *error = core.errorString();
        return {};
    }
    using GetSystemInfo = void (*)(SystemInfo *);
    const auto getSystemInfo = reinterpret_cast<GetSystemInfo>(core.resolve("retro_get_system_info"));
    if (!getSystemInfo) {
        if (error)
            *error = QStringLiteral("%1 is not a libretro core").arg(path);
        return {};
    }
    SystemInfo info{};
    getSystemInfo(&info);
    return { QString::fromUtf8(info.library_name ? info.library_name : ""),
             QString::fromUtf8(info.library_version ? info.library_version : "") };
}

CoreInfo readCoreInfo(const QByteArray &output) {
    CoreInfo info;
    for (const QByteArray &line : output.split('\n')) {
        if (line.startsWith("name="))
            info.name = cleaned(QString::fromUtf8(line.mid(5)), 32);
        else if (line.startsWith("version="))
            info.version = cleaned(QString::fromUtf8(line.mid(8)), 32);
    }
    return info;
}

QString readVersion(const QByteArray &output) {
    static const QRegularExpression version(QStringLiteral("(?:Version: |-- v)(\\d+\\.\\d+(?:\\.\\d+)?)"));
    const QRegularExpressionMatch match = version.match(QString::fromUtf8(output));
    return match.hasMatch() ? match.captured(1) : QString();
}

std::optional<QString> bundleVersion(const QString &program) {
    const QString folder = QFileInfo(QFileInfo(program).canonicalFilePath()).absolutePath();
    if (!folder.endsWith(QLatin1String(".app/Contents/MacOS")))
        return std::nullopt;
    QFile plist(folder + QStringLiteral("/../Info.plist"));
    if (!plist.open(QIODevice::ReadOnly))
        return QString();
    // An XML property list, as Xcode leaves an app's; a binary one says
    // nothing.
    static const QRegularExpression version(
        QStringLiteral("<key>CFBundleShortVersionString</key>\\s*<string>\\s*(\\d+\\.\\d+(?:\\.\\d+)?)"));
    const QRegularExpressionMatch match = version.match(QString::fromUtf8(plist.readAll()));
    return match.hasMatch() ? match.captured(1) : QString();
}

QString achievementsHash(const QString &fileName) {
    return QString::fromLatin1(QCryptographicHash::hash(QFileInfo(fileName).completeBaseName().toUtf8(),
                                                        QCryptographicHash::Md5).toHex());
}

} // namespace libretro
