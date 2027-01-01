#pragma once
#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QProcessEnvironment>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>

#include <optional>

// The Arcade's recomp engines: projects of one author's toolkit
// (recomp-common), each a program per game, each game's code translated
// ahead of time to C++ and built into a program of its own for one exact ROM
// set, with a launcher OSD/OS never starts and its own online service: CPS-2
// Recomp (github.com/tmcleroy/cps2recomp: Capcom's CPS-2 and CPS-1 games),
// SF3comp (github.com/tmcleroy/sf3comp: the CPS-3's games) and Spelunkomp
// (github.com/tmcleroy/spelunkomp: shooting games on Cave's, Toaplan's,
// Psikyo's and other boards), each GPL-3.0-only. Each is a row of
// modules/arcade/recomp-projects.json
// (Project), its version and archives' SHA-256 in scripts/engines.env under
// its own prefix, and the list of the sets it plays (its sets file, made by
// scripts/make-recomp-sets.py): data, not code. Their programs hold the
// games' translated code, so OSD/OS never ships them: Settings → Arcade →
// <its name> downloads the project's release that engines.env pins, when the
// user asks, checked against its SHA-256 (ProgramInstaller::recomp()), into
// <data>/arcade/<its id>, with an empty portable.txt for its launcher. A game
// is started with its project's options for what it keeps (dataArgs) set to
// the folder its launcher keeps for it there, user/<the game's name>, so its
// settings and saves last from one game to the next. Where a project has
// no release for the system (CPS-2 Recomp on FreeBSD and OpenBSD), OSD/OS's
// package may bring its own build of the programs instead, made from the project's source with none of a game's
// code (packagedFolder()). What is here: the projects, where each goes and
// its programs are on each system, the sets each plays and their check, with
// nothing of a process or the network, so tests/recomp_test.cpp drives it.
namespace recomp {

// The engines' kind.
inline constexpr const char *kKind = "recomp";

// A project, as recomp-projects.json has it, its pins from engines.env.
struct Project {
    QString id;          // "cps2recomp": its engine's id (games' options, Settings' engines, its filter)
    QString name;        // "CPS-2 Recomp": what OSD/OS calls it
    QString about;       // what it is, a line for its page
    QString license;     // "GPL-3.0"
    QString size;        // its download's size, about: "some 250 MB"
    QString repo;        // "tmcleroy/cps2recomp": its GitHub repository, whose releases it comes from
    QString pins;        // "CPS2RECOMP": engines.env's prefix (<pins>_VERSION, <pins>_LINUX_ARM64_SHA256 ...)
    QString archive;     // "CPS2Recomp": its archives' names' start, and the folder in Linux's and Windows'
    QString app;         // "CPS-2 Recomp": its macOS app, "<app>.app"
    QString launcher;    // "cps2recomp-launcher": its launcher, which says the release is there
    QString romOption;   // "--rom" ("--roms" for Spelunkomp's): what its programs take a set by
    QString sets;        // "recomp-sets.json": the list of the sets it plays, beside the projects' file
    QString tag;         // "CPS2R": its short mark on a room of its in Online Games and LAN Games
    QString online;      // its online service, whose lobby lists its matches (recompnet::lobbyUrl())
    // Its online play through the service (the row's "netplay"): the
    // protocol the version pinned speaks, which its lobby lists matches by
    // (CPS-2 Recomp's own number; SF3comp's 3000 and Spelunkomp's 4000 more
    // than their own, as their lobbies count them); the arguments that host
    // a match (onlineHost), put it in the lobby (onlineListed), name the
    // player ("{name}"), let viewers in as its launcher does by default
    // (onlineSpectators), join a match by its code and watch one ("{code}"),
    // and, in a game of more than two, say how many play at this machine
    // ("{people}"); the arguments that hold this player's buttons back a
    // number of frames, on the local network too ("{delay}": netDelay, the
    // row's "delay"; CPS-2 Recomp's a default its own menu's choice comes
    // before, SF3comp's the host's for both); and whether a match hosted
    // without onlineListed is one only those given its code join
    // (onlineUnlisted), what Host Password hosts with
    // (recompnet::Way::Unlisted); and whether its service says
    // which game a code is (onlineCodeLookup: the row's "codeLookup", GET
    // <service>/v1/code/<CODE>), which Online Games' Join by Code asks it
    // for a match out of its lobby.
    int onlineProtocol = 0;
    QStringList onlineHost, onlineListed, onlineName, onlineSpectators, onlineJoin, onlineWatch, people, netDelay;
    bool onlineUnlisted = false;
    bool onlineCodeLookup = false;
    // Its play on a home network without the service, for LAN Games: the
    // UDP port its programs host on, and the arguments that host, join and
    // watch such a game, "{port}" and "{address}" in them the host's
    // ("--host {port} --net-service off").
    int lanPort = 0;
    QStringList lanHost, lanJoin, lanWatch;
    bool prereleases = false;   // whether the scheduled raise takes its pre-releases
    // Whether its programs have a menu that Coin and Start, or Esc, open
    // (the row's "menu", true where it says none). TAD reComp's have none:
    // Esc, or Coin and Start held together for two seconds, ends them.
    bool menu = true;
    // What its programs (of the version pinned) read a set as: "zip", "7z",
    // "folder" (the row's "romFormats"; all three where it says none). A set
    // of another kind that OSD/OS reads plays from a folder of its files that
    // OSD/OS makes (makeCopy()), where its programs read a folder.
    QStringList romFormats;
    // Its programs' own options for what they keep, as its launcher gives
    // them: "{data}" in them the game's folder (dataFolder()), and the
    // folders made in that folder before a game starts ("saves"). None, and
    // its programs keep nothing between games.
    QStringList dataArgs;
    QStringList dataFolders;
    // The arguments that tell its programs the picture's shape for a run,
    // over what their menu keeps (the row's "shape"): the cabinet's 4:3
    // (3:4 stood up) and the whole screen (CPS-2 Recomp's and SF3comp's
    // "--features display_shape=0" and "=2"). None (Spelunkomp's, whose
    // programs have no picture over the whole screen): its programs' own.
    QStringList shapeCabinet, shapeFill;
    // The arguments that show a game made for a monitor on its side as its
    // board sends the picture, for a monitor turned the way the game's own
    // was (the row's "turn": "board"), and turned half round, for one
    // turned the other way ("half"): CPS-2 Recomp's "--features
    // display_turn=1" (its Picture turned: On its side), Spelunkomp's
    // "--features screen=1" and "=2" (its Screen: As the cabinet). None,
    // and its programs stand such a game's picture up on the screen as it
    // is, whichever way the monitor is turned (turnArguments()).
    QStringList turnBoard, turnHalf;
    // The arguments that fit the picture to a screen of fewer lines than it
    // has, at any size (the row's "fit"): Spelunkomp's "--features
    // scaling=1" (its Scaling: Fill the window). Its programs' own Whole
    // pixels draws a picture taller than the screen at its own size, its
    // top and its foot off the screen: a game stood up on 240 lines, 320
    // tall. None: its programs fit it themselves (fitArguments()).
    QStringList fit;
    // The arguments that have its programs draw for a 15 kHz arcade monitor
    // on Game's Own Mode, and on a display output whose own mode is one
    // they take for such a monitor's (crtArguments()) (the row's "crt"):
    // recomp-common's "--features
    // crt_output=2" (its CRT output: Arcade monitor). Full screen on the
    // mode the screen is on, the board's lines one for one, the frames
    // paced by its refreshes, and the in-game menu in its compact letters
    // on the board's own pixels; else the menu is drawn on the mode's
    // columns as though they were square, a sixth as wide as its letters
    // should be on 1920 of them.
    QStringList crt;
    // The arguments that leave out what its programs can't do on a
    // Raspberry Pi's console, where they draw through OSD/OS's SDL 3 on
    // KMS/DRM (the row's "piConsole"): CPS-2 Recomp's "--features
    // -display_shader", its Display page's Shader off whatever its settings
    // say. A shader needs OpenGL 3.3, which a Pi's Mesa doesn't give; chosen
    // in its menu, its program gave up the shader and then found no way to
    // draw in the window it made again, and the game didn't start again
    // until the setting was put back by hand ("SDL window: Couldn't find
    // matching render driver").
    QStringList piConsole;
    // Where its programs read which gamepad input does what (the row's
    // "pad"): the file in the game's folder ("settings.ini", recomp-common's
    // [gamepad1] lp = x), and its programs' names for Button 1 to 8, Coin
    // and Start in that order (controllers::kArcadeInputs: CPS-2 Recomp's
    // "lp" ... "hk", "", "", "coin", "start"; "" for one they haven't).
    // None, and the players' Game Buttons don't reach its programs.
    QString padSettings;
    QStringList padActions;
    // How many players' gamepads its programs read (the row's "pad"'s
    // "players", 1 to 6): [gamepad1] to [gamepad<n>], and the players 1 to
    // n of [controllers]. recomp-common's programs read four
    // (kBindMaxPlayers), TAD reComp Programs' six (kMostPlayers), and
    // OSD/OS writes every player it has up to that, so that no player's pad
    // is left for a program to seat by itself: TAD's seats a pad its
    // [controllers] doesn't list in the first free seat as the pad appears,
    // and a listed pad that appears after it in its own seat, taken or not,
    // which can put two pads on one player and leave another seat empty.
    int padPlayers = 4;
    // The programs' own bindings on the gamepad of what isn't a Game Button
    // (the row's "pad"'s "tools", by action, as SDL names the input):
    // Spelunkomp's and Neogecomp's training tools, "point_back" on
    // "leftshoulder" and so on. Their programs fire such an action beside a
    // Game Button bound to the same input, never checking one against the
    // other, so a player whose Game Buttons take a tool's input has that
    // tool written "none", unless the player bound it elsewhere in the
    // launcher's Controllers page (withPadButtons()).
    QMap<QString, QString> padTools;
    // Whether its programs read recomp-common's [keyboard<n>] (the row's
    // "pad"'s "keyboard": true): a key by SDL's name for each direction and
    // each of the row's actions, written for players 1 to 4 as MAME has them
    // (controllers::arcadeKeysSdl()) by withPadButtons(). TAD reComp
    // Programs' [keyboard] has MAME's keys by itself.
    bool padKeyboard = false;
    // Whether its programs read a set of every kind (romFormats).
    bool readsEveryFormat() const;
    // From engines.env: the version OSD/OS downloads, and each system's
    // archive's SHA-256.
    QString version;
    QHash<QString, QString> sha256;
};
// The projects (modules/arcade/recomp-projects.json), their pins read from
// engines.env as the build took it (OSDOS_ENGINE_PINS); none, with why, for a
// file that can't be read. A project without a version pinned is left out.
QList<Project> readProjects(const QString &path, QString *error = nullptr);
// A key of engines.env as the build took it ("CPS2RECOMP_VERSION"); "" for
// none.
QString pin(const QString &key);

// The system a release is for, by the name its archives carry:
// "linux-arm64", "linux-x86_64", "windows-x64", "macos", "freebsd-amd64" or
// "openbsd-amd64"; "" for one it has none for (another processor). os is the
// system's ("linux", "windows", "macos", "freebsd", "openbsd"), arch
// QSysInfo::currentCpuArchitecture()'s; thisSystem() this machine's.
QString systemOf(const QString &os, const QString &arch);
QString thisOs();
QString thisSystem();
// Why there is nothing to download for that system, for Settings' row:
// none of the project's releases is for it, or the release engines.env
// pins has no archive for it (no SHA-256 pinned for it); "" where there is
// one.
QString unavailableReason(const Project &project, const QString &os, const QString &arch);

// The release's archive for a system ("CPS2Recomp-linux-arm64.tar.gz",
// "CPS2Recomp-windows-x64.zip", "CPS2Recomp-macOS.zip",
// "TADreComp-freebsd-amd64.tar.gz"), the SHA-256
// engines.env pins for it, and where it is downloaded from: the project's
// GitHub release of the version. "" (an empty URL) for none.
QString archiveName(const Project &project, const QString &system);
QString sha256Of(const Project &project, const QString &system);
QUrl archiveUrl(const Project &project, const QString &system);

// Where it is installed: <data>/arcade/<its id>, the release's folder
// (Linux, Windows), or the folder its app is in (macOS), portable.txt and
// the user folder at its top either way.
QString installFolder(const Project &project, const QString &dataRoot);
// The folder the programs are in: the installed folder, or on macOS the
// app's Contents/MacOS.
QString programsFolder(const Project &project, const QString &installFolder, const QString &system);
// A game's program by its id ("sfa2"; "sfa2.exe" on Windows), and the
// project's launcher, which says the release is there (OSD/OS never starts
// it).
QString programPath(const Project &project, const QString &installFolder, const QString &system, const QString &id);
QString launcherPath(const Project &project, const QString &installFolder, const QString &system);
// A program kept packed where the disk is short: "<program>.gz" (gzfile), a
// third of its size. Unpacked beside it as its game starts (readyProgram()),
// it stays there, a few of the last played, till OSD/OS starts again.
QString packedPath(const QString &program);
// Programs from this size: not the small ones a launcher needs beside it.
inline constexpr qint64 kPackedLeastBytes = 4 * 1024 * 1024;
// Whether a system's programs are kept so: Linux's, FreeBSD's and OpenBSD's.
bool packs(const QString &system);
// The program there, whole or packed.
bool hasProgram(const QString &program);
// The program ready to start: unpacked where it is kept packed alone, and
// the others unpacked but the last played taken away. "" or why it can't be.
QString readyProgram(const QString &program);
// The folder's programs (of at least kPackedLeastBytes, but `launcher`) that could be
// packed and aren't.
QStringList unpackedPrograms(const QString &folder, const QString &launcher);
// One of them packed, and the whole one taken away unless it has been
// started since. "" or why not, the whole one then as it was. go: asked on
// the way, false stops it (gzfile::pack()).
QString packProgram(const QString &program, const std::function<bool()> &go = {});
// The copies readyProgram() left, gone: made again as their games start, so
// that one a power cut left short is never started.
void removeUnpacked(const QString &folder);
// The launcher's path from the archive's top, at the top or a folder down:
// what ProgramInstaller looks for in it.
QString archiveProgram(const Project &project, const QString &system);
// The version installed, as its SOURCE.txt names its source's tag
// (".../tree/v2.1.0", ".../tree/v0.2.0-beta.2"); "" where it doesn't say.
QString installedVersion(const Project &project, const QString &installFolder, const QString &system);
// The version those programs go by online, in their service's list of
// matches, where the SOURCE.txt names another than its own: a release that
// built only some of its games keeps the release before's programs of the
// others, and all of them say that one's version ("The programs of the games
// other than ... are those of 0.16.0-beta.1: .../tree/v0.16.0-beta.1",
// Spelunkomp 0.16.1's). "" where they go by the version installed.
QString installedOnlineVersion(const Project &project, const QString &installFolder, const QString &system);
// Whether the version have ("0.9.0-beta.1") comes before want
// ("0.10.4-beta.1"), as a release's tags are ordered: by their numbers, and
// a pre-release ("2.4.0-beta.2") before its release ("2.4.0"). False where
// either isn't a version (an empty one: a SOURCE.txt that says none).
bool olderVersion(const QString &have, const QString &want);

// The programs OSD/OS's own package brings where the project has no release
// for the system: FreeBSD's and OpenBSD's packages carry CPS-2 Recomp's,
// built by OSD/OS from its source at the version engines.env pins with none
// of a game's code in them (scripts/build-cps2recomp.sh), which play the
// sets in its interpreters, and the other engines' (scripts/build-recomp-
// bsd.sh), which the Linux arm64 package carries too for SF3comp, whose
// releases have none for it. A program per
// game, by the game's id, in <prefix>/lib/osdos/<its id> (libraryFolder is
// <prefix>/lib/osdos), without the launcher; their licences and the
// SOURCE.txt naming their tag in <prefix>/share/osdos/<its id> (shareFolder
// is <prefix>/share/osdos).
QString packagedFolder(const Project &project, const QString &libraryFolder);
QString packagedNotices(const Project &project, const QString &shareFolder);
// The version those programs are built from, as their SOURCE.txt names
// its tag ("at tag v2.1.0"); "" where it doesn't say.
QString packagedVersion(const Project &project, const QString &shareFolder);
// The version they go by online, where that SOURCE.txt says another ("known
// online as 0.16.0-beta.1: .../tree/v0.16.0-beta.1").
QString packagedOnlineVersion(const Project &project, const QString &shareFolder);

struct Game;
// A player's folder's name for a game named so, as the project's launcher
// names it (recomp-common's FolderName()): the name as it is, but on Windows
// (windows), which refuses them, with ':' as " -", < > " / \ | ? * and the
// control characters left out, and no dot or space at its end ("_" for
// nothing left).
QString folderName(const QString &name, bool windows);
// A game's folder for what its program keeps (its settings.ini, its saves):
// <data>/arcade/<its id>/user/<folderName() of the game's name>, the folder
// its launcher keeps for it in portable mode, so the two share it; or, once
// that launcher has moved it there, <the project's name>/Games/<the same>
// in user (recomp-common's CollectionGameFolder(), in SF3comp 1.0.0 and
// Spelunkomp 0.14.0-beta.1), so what a game kept isn't left behind. Never
// in the folder of the programs a package brings (packagedFolder()), which
// isn't the user's.
QString dataFolder(const Project &project, const QString &dataRoot, const Game &game, bool windows);
// The row's dataArgs with "{data}" that folder, its "/" kept on every system
// (CPS-2 Recomp's programs take the folder of --eeprom by its last "/").
QStringList dataArguments(const Project &project, const QString &folder);
// The folders to make before the game starts: the game's folder and the
// row's dataFolders in it.
QStringList dataFolders(const Project &project, const QString &folder);
// The arguments (the row's "shape") that give a game whose picture is
// `game` wide to its height its shape on a screen whose glass is `screen`
// (4:3, 16:9) wide to its height, driven at `mode`: a program draws the
// cabinet's shape in the mode's pixels as though they were square, which a
// TV's 720 x 480 (4:3 glass) shows narrower, black at its sides, and the
// screen's own mode for a game (a board's lines) far narrower. Where they
// aren't square, the cabinet's or the whole screen's, the one nearer the
// game's shape on the glass; nothing where they are (`screen` 0: the
// screen's pixels as square), its programs' own choice standing. `fill`
// (Emulator Video's Fit to Screen): the whole screen.
QStringList shapeArguments(const Project &project, double game, double screen, const QSize &mode, bool fill);
// The arguments (the row's "turn") that stand a game's picture upright on a
// monitor turned `monitor` degrees clockwise (90: Turned Right, its top on
// the right as you face it; 270: Turned Left; 0: as it is), for a game
// whose screen its board turns `rotate` degrees (MAME's ROT270: its
// picture's top at the right): the board's picture as it is where the
// monitor is turned as the game's own was, turned half round where it is
// turned the other way. Nothing for a monitor as it is; std::nullopt
// where its programs can't: a game of an ordinary monitor on a turned one,
// or a turn the row has no arguments for.
std::optional<QStringList> turnArguments(const Project &project, int rotate, int monitor);
// The row's "fit" for a picture of `pictureLines` lines on a screen of
// `screenLines`, where it has more; nothing where it fits, or with the
// screen's lines unknown (0).
QStringList fitArguments(const Project &project, int pictureLines, int screenLines);
// The row's "crt" for a game of `board` columns and lines at `rate` Hz,
// drawn across a screen on the mode `screen` at `refresh` Hz (0: unknown),
// where that mode is one its programs take for an arcade monitor's
// (recomp-common's ArcadeModeIndex()): the board's lines, or 240 for a
// board of fewer, on 1920 columns or more, or exactly the board's columns
// and lines, no further than 5 Hz from its rate. Nothing on any other,
// where they stay on the screen's mode and draw as they do without it.
QStringList crtArguments(const Project &project, const QSize &board, double rate, const QSize &screen, double refresh);
// Whether what is drawn on a mode's pixels as though they were square comes
// out far too narrow on a screen of glass `screen` (4:3, 16:9; 0 unknown):
// they stand less than two thirds as wide as high there (a 15 kHz screen's
// 240 or 288 lines of 720 columns or 1920).
bool narrowPixels(double screen, const QSize &mode);
// Whether its programs draw the picture so there: a row without arguments
// that fill the screen with it ("shape"). Their menu they always do.
bool squeezed(const Project &project, double screen, const QSize &mode);
// Every "--features <list>" of a program's arguments as one, at the first
// one's place, their lists joined with commas in their order: Spelunkomp's
// programs read the last --features alone (CPS-2 Recomp's and SF3comp's
// join them so themselves).
QStringList joinFeatures(const QStringList &arguments);

// Why a program said it stopped, from its output: its last line of
// "<game's name>: why" (how it says it couldn't start: a set's file
// missing, the ROM not found), else its last line but ALSA's own; "" for
// none. What it says of its sets as it starts ("<game's name>: the set
// <set> (...)", "... without <set> (...): why") is never the reason.
QString lastError(const QString &output, const QString &gameName);

// --- The players' Game Buttons (the row's "pad") ---

// The most players a row's "pad" can name (OSD/OS's own players,
// controllers::kPlayers).
constexpr int kPadMostPlayers = 6;
// What OSD/OS last wrote of the players' buttons, by section and action
// ("gamepad1" → "lp" → "x"), kept beside the file (padWrittenPath()) to
// tell its lines from those the player changed in the game's menu since.
using PadWritten = QMap<QString, QMap<QString, QString>>;
// An input.cfg token as the programs name the input (SDL's names): a button
// as it is ("x", "rightshoulder"), a trigger without its sign
// ("righttrigger"), and "none" for nothing and for a stick pushed, which
// they don't bind.
QString padInputName(const QString &token);
// settings.ini's text with each player's Game Buttons (players: for each
// player, controllers::kArcadeInputs tokens, as ArcadeBinds::sdlFor() has
// them; none for a player without a pad or on Engine's), for the row's
// players (padPlayers): under [gamepad<n>], the row's action for each = its
// input, and each of the row's tools (padTools) that the programs bind to
// one of those inputs = none, unless a line of the player's own binds it
// elsewhere; and which pad is which player's (guids: each
// player's pad's SDL GUID, as controllers::playerGuids() has them, "" for
// none), under recomp-common's [controllers], <GUID> = <n> (the second pad
// of a kind <GUID>-2, in the players' order), as MAME's mapdevice lines
// are, so that a program gives each player the pad Settings → Controls →
// Players does, not the pads in the order it found them; the rest of the
// file as it was. A line OSD/OS wrote before (before) that it writes no
// more, still as written, is taken away, the programs' own layout or order
// back for it (Engine's chosen since, a player's pad changed); one the
// player changed is left. *after: what it wrote now.
QString withPadButtons(const QString &ini, const Project &project, const QList<QStringList> &players,
                       const QStringList &guids, const PadWritten &before, PadWritten *after);
// The file beside the game's settings that says what OSD/OS last wrote of
// its buttons: <folder>/osdos-buttons.json.
QString padWrittenPath(const QString &folder);
// The players' Game Buttons written into the game's settings in `folder`
// (withPadButtons()), each file written whole and only where it changes;
// nothing for a row without "pad". False, with why, where one couldn't be.
bool writePadButtons(const Project &project, const QString &folder, const QList<QStringList> &players,
                     const QStringList &guids, QString *error = nullptr);

// The variables that fit recomp-common's in-game menu to OSD/OS's controls,
// over the rest of the program's environment, as recomp-common's launcher
// gives them to the games it starts from its Controllers page:
// RECOMP_MENU_CONFIRM=east where player 1's Select / OK in Settings →
// Controls is the right face button and not the bottom one (selectInputs:
// the inputs of player 1's pad that do it, input.cfg's tokens, "b" the right
// one and "a" the bottom one by their place, as OSD/OS's SDL 2 and the
// programs' SDL 3 both name them), so that the menu confirms with the button
// OSD/OS's own menus do and goes back with the other, where it would
// otherwise confirm with the bottom one; and RECOMP_MENU_TABS=0 where a
// player plays on an OSD/OS JAMMA stick (jammaStick), whose Buttons 5 and 6
// are the shoulder buttons the menu would otherwise turn its tabs with, on
// every pad: its tabs are then turned on its row of tabs with Left and
// Right. Nothing for a row without the menu ("menu": false), and nothing
// that `environment` sets already (a user's own, which the game has from
// there).
QList<QPair<QString, QString>> menuEnvironment(
    const Project &project, const QStringList &selectInputs, bool jammaStick,
    const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment());

// --- The sets it plays (modules/arcade/recomp-sets.json, made by
// scripts/make-recomp-sets.py from the release's game.cfg files) ---

// A file a program reads, as game.cfg names it, with its CRC-32, and its
// SHA-1 where the list gives one: a hack's file whose patcher kept the
// original's CRC-32 (Neogecomp's retranslations), which its program tells
// from the original's by it.
struct File {
    QString name;
    quint32 crc = 0;
    QByteArray sha1;
};
// A set a game's program plays: its own (the set it is translated from),
// or another region's that also plays (game.cfg's other_set), whose
// program and key it reads in place of the set's own, and its graphics
// where it has its own (Final Fight's Japanese set: none for the rest,
// which read the game's).
struct Variant {
    QString set;
    QString name;
    QList<File> program;
    QList<File> key;        // none on a CPS-1
    QList<File> graphics;   // none where they are the game's
};
struct Game {
    QString id;        // its program's name: "sfa2"
    QString name;      // "Street Fighter Alpha 2"
    // The sets looked for beside it: "sfa2"; a hack's the game it is made of
    // and its BIOS set ("kof94", "neogeo").
    QStringList parents;
    Variant own;       // "sfa2u"
    QList<Variant> others;
    QList<File> graphics, soundProgram, samples;
    bool cps1 = false;
    int players = 2;
    QStringList buttons;
    QStringList display;   // its display features: "widescreen"
    // The picture and rate its program runs at: the board's (a CPS-2's
    // 384 x 224 at 59.637405 Hz), and its screen's turn where the list says
    // one (a Cave game's 270); 0 where it doesn't, MAME's figures then
    // saying it.
    int width = 384;
    int height = 224;
    double refresh = 0;
    int rotate = 0;
};
struct Catalog {
    QString version;
    QList<Game> games;
    // A set it plays (a game's own or another region's), by name, to its
    // game's place in games.
    QHash<QString, int> bySet;
    // The game a set is played as; nullptr for a set it doesn't play.
    const Game *gameOf(const QString &set) const {
        const auto it = bySet.constFind(set);
        return it == bySet.constEnd() ? nullptr : &games.at(*it);
    }
};
// The list read; an empty one, with why, for a file that can't be read or
// isn't one.
Catalog readCatalog(const QString &path, QString *error = nullptr);

// --- A set checked against what its program reads, as the program itself
// looks for its files (CPS-2 Recomp's machine/romset.cpp, LoadRomSet()) ---

// Where a set's files are looked for: the set's own zip, 7z or folder
// (setPath), then the zips and 7zs named after the game's set, its parents
// and every other region's set beside it (inside the folder, for a folder,
// as the program looks), those of them that are there.
QStringList placesOf(const Game &game, const QString &setPath);
// What a check holds against: each of those places as it is now (a file's
// size and time, a folder's files' too, "none" for one not there), by its
// path. A check holds while they are the same.
QHash<QString, QString> stampsOf(const Game &game, const QString &setPath);
// The CRC-32 of a file's bytes, as zip and the programs make it.
quint32 crc32Of(const QByteArray &data);

struct Verdict {
    bool ok = false;
    // Why not, as the program's launcher says it: the file missing or not
    // the one expected, with its CRC-32.
    QString problem;
    // It plays from a copy of its files in a folder (makeCopy()): every file
    // is there, but some only in an archive of a kind its programs don't
    // read (a .7z, for a version that reads zips and folders).
    bool copy = false;
    // The places as they were (stampsOf()).
    QHash<QString, QString> stamps;
};
// Whether the program plays set (one of the game's) from setPath: every
// file it reads there with the CRC-32 it is made from, nothing inflated (a
// zip's and a 7z's table, a folder's files read for their CRC-32) but a file
// with a SHA-1 (File::sha1), whose contents are read. In an archive a file
// is found by its CRC-32 whatever its name, in a folder by its name. The
// program and its key are the set's own, else another region's whose files
// are all there (the set named first), as the program takes them; the
// graphics, sound program and samples every region's. With formats (a
// project's romFormats; none for every kind) that leave out a kind the set's
// places have, the set is checked again as the programs would see it: where
// it passes only with every kind, it plays from a copy (copy) where they
// read a folder, else not ("needs a .zip").
Verdict checkSet(const Game &game, const QString &set, const QString &setPath, const QStringList &formats = {});
// The archives set plays from at setPath: its own, then those beside it with a
// file it needs, none that it plays without (which LAN Play hands to a
// machine that hasn't the game, LanFiles.h). None for a set that doesn't
// pass, or that is a folder. Slow as checkSet() is: never on the UI thread.
QStringList archivesOf(const Game &game, const QString &set, const QString &setPath, const QStringList &formats = {});
// The kind a set's own file is: "folder", "7z" or "zip".
QString formatOf(const QString &setPath);

// --- A set played from a copy of its files (Verdict::copy) ---

// The folder of an engine's copies, <data>/arcade/<its id>/sets, taken away
// with the engine; a set's copy in it, sets/<set>, a folder of the files its
// program reads under the names its list gives them, and beside it
// <set>.source, the places it was made from as they were (stampsOf()),
// written last: a copy without it, or whose places have changed since, is
// made again.
QString copiesFolder(const Project &project, const QString &dataRoot);
QString copyPath(const Project &project, const QString &dataRoot, const QString &set);
// Whether the set's copy is there, made from its places as they are now.
bool copyIsCurrent(const Game &game, const QString &setPath, const QString &copy);
// The copy of set (one of the game's) made at copy from its places
// (setPath's, as placesOf() has them): each archive with a file it needs
// unpacked aside (a 7z's solid blocks decoded in memory, as ProgramInstaller
// allows them), the files taken by their CRC-32, a folder's by name, all of
// it in a folder beside the copy (".<set>.part") checked as a folder
// (checkSet()) and renamed into place once whole, its .source after. "" once
// made, else why not, nothing left of it. Slow for a big set: never on the
// UI thread.
QString makeCopy(const Game &game, const QString &set, const QString &setPath, const QString &copy);
// The copies in folder other than keep's (a set gone from the folder, or
// that now plays from its own file), and what a copy cut short left,
// taken away.
void dropCopies(const QString &folder, const QSet<QString> &keep);

} // namespace recomp
