#pragma once
#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <optional>

#include "../../modetest/ModeLine.h"
#include "../../util/Board.h"

class QHostAddress;
class QIODevice;
namespace mame { struct Machine; }

// The Arcade module's second engine: RetroArch with the FinalBurn Neo core
// (FBNeo), for the games it has, where RetroAchievements' high scores and
// online play are. What is asked of it and made of what it says, with no
// process of its own, so tests/arcade_test.cpp can drive it.
namespace libretro {

// RetroArch's program: <data>/bin/retroarch (one of the user's own, as
// MAME's drop-in is), else the package's own (packagedProgram()), else
// retroarch on the PATH, else Debian's /usr/bin/retroarch, the BSDs'
// /usr/local/bin/retroarch or the Mac's RetroArch.app; on Windows the one
// Settings → Arcade → FinalBurn Neo downloaded (downloadedRetroArch()), a
// RetroArch folder beside OSD/OS, or where its builds and installers
// commonly put it; on Linux last, Flathub's (kFlatpakId), by the launcher
// Flatpak exports for it, which loads a core of OSD/OS's from where its
// sandbox sees it (flatpak::sharedPath()). "" for none.
QString programPath(const QString &dataRoot);
inline constexpr char kFlatpakId[] = "org.libretro.RetroArch";
// The RetroArch OSD/OS's Linux arm64 package brings, beside FinalBurn Neo's
// cores (<prefix>/lib/osdos/retroarch, scripts/build-retroarch.sh): the
// version every machine plays with, built with TLS, where Debian's has none
// and asks RetroAchievements over plain HTTP. "" where no package has one.
// It is played with while the system's certificates are where it reads them
// (kSystemCertificates: without the file it ends at its first request), and
// until it is found not to start (leavePackagedProgram()).
QString packagedProgram();
// Whether that program's network gamepad, which the credits bought are put in
// through, listens on this machine alone: OSD/OS's own RetroArch is made to
// (scripts/retroarch-fixes.patch); any other listens to the whole network,
// where anyone could press its buttons or write past its memory with a
// player's number it doesn't check.
bool privateGamepad(const QString &program);
inline constexpr char kSystemCertificates[] = "/etc/ssl/certs/ca-certificates.crt";
// The package's RetroArch said nothing when asked its version (a library it
// needs isn't on this system): the system's own from here on, until the app
// starts again.
void leavePackagedProgram();
// programPath()'s choice between the package's and the others, for the
// tests: the package's program, whether the certificates are there, and
// whether it was left.
QString packagedProgramToPlay(const QString &program, bool certificates, bool left);
// For the tests: a folder taken for the prefix the app is installed under
// ("" for the app's own again), with the package's RetroArch not left.
void setPackagePrefix(const QString &prefix);
// The folder a Linux package of OSD/OS's keeps its own libraries in,
// <prefix>/lib/osdos (/opt/osdos/lib/osdos on the image): FinalBurn Neo's
// cores, its RetroArch, and the SDL 3 the recomp engines' games draw on a
// console with (recompsdl::consoleEnvironment()).
QString packageLibraryFolder();
// And the one it keeps its own data in, <prefix>/share/osdos: the
// licences of the programs it brings (the BSD packages' CPS-2 Recomp's, in
// cps2recomp/).
QString packageShareFolder();
// Where Settings → Arcade → FinalBurn Neo puts RetroArch on Windows:
// <data>/arcade/retroarch/RetroArch-Win64/retroarch.exe.
QString downloadedRetroArch(const QString &dataRoot);

// The FinalBurn Neo core: the one OSD/OS's package brought (packagedCore()),
// built from the commit scripts/engines.env names, so that every machine
// plays with the same one, unless the user chose libretro's newest over it
// (latestChosen()); else the one Settings → Arcade → FinalBurn Neo
// downloaded for a build that brought none (<data>/arcade/retroarch/cores);
// else an older OSD/OS image's (/usr/local/lib/libretro), else one installed
// for the system's or the user's RetroArch. "" for none.
QString corePath(const QString &dataRoot);
// Settings → Arcade → FinalBurn Neo → Upgrade to Latest: the file beside the
// downloaded core that says the user chose libretro's newest core over the
// package's, and whether they did (the file and the core both there). A
// core downloaded without it, before OSD/OS brought its own, is left aside.
QString latestChosenMarker(const QString &dataRoot);
bool latestChosen(const QString &dataRoot);
// FinalBurn Neo's list of its arcade games (its DAT): the package's,
// downloaded or the image's, as corePath() looks; "" for none.
QString datPath(const QString &dataRoot);
// Where Settings → Arcade → FinalBurn Neo puts the core, its list and its
// licence: <data>/arcade/retroarch/cores/fbneo_libretro.so (.dylib on a
// Mac), <data>/arcade/retroarch/fbneo-arcade.dat, and fbneo-license.txt.
QString downloadedCore(const QString &dataRoot);
QString downloadedDat(const QString &dataRoot);
QString downloadedLicense(const QString &dataRoot);
// Where every package of OSD/OS's puts the core it brings, built from
// FinalBurn Neo's source at the commit scripts/engines.env names
// (scripts/build-fbneo.sh), with its list: in the bundle's Frameworks and
// Resources on a Mac, beside osdos.exe on Windows (fbneo-arcade.dat), else
// under the app's own prefix, <prefix>/lib/osdos/ and
// <prefix>/share/osdos/fbneo/, the prefix being the folder above the app's
// (/opt/osdos on the OSD/OS image, /usr/local on the BSDs).
QString packagedCore();
QString packagedDat();
// FinalBurn Neo's licence as every package of OSD/OS's brings it, with the
// LAN core (lanCorePath()): beside osdos.exe on Windows
// (fbneo-license.txt), in the bundle's Resources on a Mac, else in
// <prefix>/share/osdos/fbneo/license.txt.
QString packagedLicense();
// OSD/OS's own FinalBurn Neo core for the local network, which comes with
// the app (scripts/build-fbneo-lan.sh): the app's own, where packagedCore()
// is, else one put in <data>/arcade/retroarch/cores (osdos_lan_libretro.so,
// .dylib, .dll) for a build that brought none. "" for none. It names itself
// kLanCoreName, which RetroArch won't let a machine with another core join,
// with no slash in it: RetroArch makes folders of a core's name for its
// options and remap files (coreRemapPath()).
// It seats the game's players in the order they first press COIN or START
// (the host's player 1 is player 1), whichever machine and port they are on;
// with a CV1000 game the board's video memory isn't in netplay's states, and
// the game waits from power on until player 2 presses something, so that it
// starts on every machine at the same frame.
QString lanCorePath(const QString &dataRoot);
inline constexpr QLatin1String kLanCoreName("OSD-OS LAN Core");

// TAD reComp's core (scripts/build-tadrecomp.sh): native versions of TAD
// Corporation's boards, Blood Bros., Cabal, Toki and Exzisus, with no game
// code in it. Every package of OSD/OS's brings it beside FinalBurn Neo's,
// built from the commit scripts/engines.env names, so that every machine
// plays with the same one; else one put in <data>/arcade/retroarch/cores
// (tadrecomp_libretro.so, .dylib, .dll) for a build that brought none. "" for
// none. It names itself kTadCoreName, by which RetroArch's rooms of it are
// known.
QString tadCorePath(const QString &dataRoot);
inline constexpr QLatin1String kTadCoreName("TAD reComp");
// The sets it plays (tadrecomp-headless --list): Cabal's, Toki's, JuJu
// Densetsu, Blood Bros.' and Exzisus'. tadTitle(): the game a set is of
// ("Blood Bros."), "" for any other set.
bool tadPlays(const QString &set);
QString tadTitle(const QString &set);
// A mod of one of them, as TAD reComp's editor names its zip
// ("<set>-<mod>-<version>", read in lower case as the games folder's names
// are): the set it is of; "" for a name that isn't one. The core tells a
// zip's set by its files, and alone plays a mod: MAME and FinalBurn Neo know
// no such set. One with the native program in it (kTadNativeProgram) plays
// as many as six players, where the board had two.
QString tadModOf(const QString &name);
inline constexpr char kTadNativeProgram[] = "maincpu.native";

// The core a game plays on in RetroArch: FinalBurn Neo's (corePath()),
// OSD/OS's for the local network (lanCorePath()), or TAD reComp's
// (tadCorePath()).
enum class Core { FbNeo, Lan, Tad };
// The core a room is hosted on, by the name its host's RetroArch gives it
// (Room::core); nothing for any other.
std::optional<Core> coreNamed(const QString &name);

// The memory RetroArch 1.20's netplay takes for a game: a state of it each
// frame, in a ring of 62 on a machine joining and of 124 on its host, and
// room for two more to compress one in (netplay_init_buffers(),
// netplay_init_serialization()).
inline constexpr int kJoinStates = 62 + 2;
inline constexpr int kHostStates = 124 + 2;
// A state's size in bytes, over the network, of a game of the board whose
// driver is sourceFile ("cave/cv1k.cpp", as FinalBurn Neo's list names it
// without its "d_"), on FinalBurn Neo's core or, with lanCore, on OSD/OS's
// LAN core (lanCorePath()); 0 for a board whose states are under 8 MiB, under
// 1 GiB in all even hosting. Measured on the arcade sets of FinalBurn Neo's
// commit 2b0c1c0, each driver started on zero-filled ROMs and what
// retro_serialize_size() scans in a rollback-netplay context added up:
// 8361 of its 8446 sets start so, and the others' sizes come from their
// drivers' scans.
qint64 netplayStateSize(const QString &sourceFile, bool lanCore);
// The memory a machine needs to play over the network a game whose state is
// stateSize: its states (kHostStates of them hosting, else kJoinStates) and
// 1 GiB more for the system, RetroArch and the core, or twice its states on
// a machine of less than 2 GiB.
qint64 netplayMemory(qint64 stateSize, bool hosting);

// FinalBurn Neo's arcade games, from its DAT (ClrMame Pro's XML), by set:
// each as MAME would describe it, for a set MAME doesn't know: its
// description (its set's name for none), year, maker, parent, driver (named
// as MAME's are: capcom/d_cps1.cpp is capcom/cps1.cpp), whether it works, a
// vertical one's rotation (90), the shape of its picture on the glass, its
// width over its height (4:3, 3:4 for a vertical one), and its size in its
// own pixels, before the rotation as MAME gives one, where the DAT says
// (<video>: Machine::aspect, width and height); no players and no refresh
// rate, which the DAT doesn't say.
// Not a BIOS set (neogeo), which games start from but which isn't one: their
// names are put in bios, for one given. Empty for a file that can't be read.
QHash<QString, mame::Machine> readDat(const QString &path, QSet<QString> *bios = nullptr);

// The shape of a game's picture in the pixels of a screen of that size and
// shape (screenAspect, 4:3 for a tube), for RetroArch (Launch::aspect):
// gameAspect, its shape on the glass, as much wider as the screen's pixels
// are narrower (720×240, JAMMA 240p, a 4:3 tube: a 4:3 game 3.0, a vertical
// one 1.6875). 0 for no size.
double viewportAspect(double gameAspect, const QSize &screen, double screenAspect);

// Whether RetroArch knows a pad by its vendor and product on this system.
// Its SDL2 joypad driver reads them out of SDL's GUID on Linux alone: on
// Windows it takes the GUID's bus and checksum for them, elsewhere nothing,
// so a pad kept for a player by them is never found, and RetroArch gives it
// the first port kept for no one (a lone pad plays as player 2).
#ifdef Q_OS_LINUX
inline constexpr bool kPadsByVendor = true;
#else
inline constexpr bool kPadsByVendor = false;
#endif

// The device RetroArch keeps for a player (input_playerN_reserved_device).
// byVendor (kPadsByVendor): "vvvv:pppp Name", the vendor and product its
// SDL GUID holds, as RetroArch's own menu writes it, or the name alone for
// a GUID without them. Otherwise the name RetroArch's SDL gives the pad:
// its mapping's among those OSD/OS hands it (controllers::padMappings()),
// whatever the GUID's checksum, else name.
QString reservedDevice(const QString &guid, const QString &name, bool byVendor);

// The joypad drivers a RetroArch program has, as far as they can be told
// without playing a game with it: whether anything was read at all (known),
// and whether it has SDL2's (sdl2), the one OSD/OS's binds are numbered for,
// Apple's Game Controller framework's (mfi) and udev's (udev).
struct JoypadDrivers {
    bool known = false;
    bool sdl2 = false;
    bool mfi = false;
    bool udev = false;
};
// What RetroArch's --features says of them: "SDL2 input/audio/video drivers:
// yes" and "UDEV/EVDEV input driver: yes", in 1.20's layout or the older
// one's (a line each, or the name on a line and the rest on the next); a
// line a build leaves out counts as no. The list has no line for MFi, which
// is a Mac's alone (readMachOLibraries()). Not known for an output without
// its "Features:" line: a program that said nothing.
JoypadDrivers readFeatures(const QByteArray &output);
// The libraries a Mac's program loads (a Mach-O file's LC_LOAD_DYLIB and
// kindred commands, of every architecture of a universal one), read from
// the file rather than asked: RetroArch.app opens as an app before it reads
// its arguments. None for a file that isn't one.
QStringList machOLibraries(QIODevice &file);
// The drivers those say it has: SDL2 for SDL2's library or framework, MFi
// for the Game Controller framework. The official RetroArch for the Mac
// (made with Xcode, Homebrew's cask among them) has MFi and HID's and no
// SDL2; one built with its Makefile has SDL2 where SDL2 was there to build
// it with. Not known for none.
JoypadDrivers readMachOLibraries(const QStringList &libraries);

// The joypad driver a game's config names (input_joypad_driver,
// Launch::joypad): SDL2's wherever the program has it, or where nothing was
// read of it (as OSD/OS always asked for before it read any); else, on a Mac,
// mfi; else the program's own (Other), udev's where it has that, which reads
// the pads by numbers of its own: OSD/OS's binds are SDL's.
enum class Joypad { Sdl2, Mfi, Other };
Joypad joypadFor(const JoypadDrivers &drivers);
// Its name in the config and the log: "sdl2", "mfi", "udev", or "" for
// RetroArch's own choice (no line written).
QString joypadName(Joypad joypad, const JoypadDrivers &drivers);
// A bind in SDL's game controller numbers (the menus', the Standard
// Gamepad's, Arcade Buttons'; RetroArch's "nul" for none) in mfi's: its
// buttons are numbered as the RetroPad's ids are (Apple's A is the RetroPad's
// B, 0; B its A, 8; X its Y, 1; Y its X, 9; Options Select, 2; Menu Start,
// 3; the D-pad 4 to 7; the shoulders 10 and 11, the sticks' buttons 14 and
// 15; Home 16), and its sticks' Y axes point up where SDL's point down, so a
// direction on axis 1 or 3 takes the other sign. An input mfi has no button
// for (a pad's Misc, paddles or touchpad), or a hat, is "nul".
QString mfiBind(const QString &sdlBind);

// What FinalBurn Neo logs once a game runs, which readLog() takes for a game
// started; TAD reComp logs the game's title and set as its only line of
// RetroArch's INFO level ("[libretro INFO] Blood Bros. (bloodbro)"), once the
// game is loaded. startedLine() is the core's.
inline constexpr char kDriverStarted[] = "[FBNeo] Driver successfully started";
inline constexpr char kTadStarted[] = "[libretro INFO]";
const char *startedLine(Core core);

// The credits bought on the Arcade screen, put in as a FinalBurn Neo game
// starts, as MAME's script puts them in (mame::coinScript()): player 1's
// coin, the RetroPad's Select (kRetroPadSelect, FinalBurn Neo's Coin),
// pressed through RetroArch's network RetroPad (Launch::coinPort) once the
// game runs (kDriverStarted in its log) and mame::kCoinDelayMs more, timed
// as MAME's are. coinDown(): whether it is down ms after the first, false
// with done once all are in.
inline constexpr int kRetroPadSelect = 2;
bool coinDown(qint64 ms, int coins, bool *done);
// RetroArch's message to its network RetroPad (struct remote_message in its
// input/input_driver.h): a RetroPad button down or let go.
QByteArray remotePadMessage(int button, bool down);

// Settings → Arcade → Show Stats, for FinalBurn Neo (Launch::stats) and
// MAME (mame::autobootScript()) alike: nothing; the frame rate (and MAME's
// speed); or that and the machine's state, its processor's load, its
// temperature and its firmware's throttling. statsOf() reads the row's
// value ("Off", "FPS", "FPS + System"; anything else Off).
enum class Stats { Off, Fps, System };
Stats statsOf(const QString &value);
// The key OSD/OS's own RetroArch (scripts/retroarch-stats.patch) reads to put
// the machine's state after the frame rate; a stock RetroArch ignores it.
inline constexpr char kSystemShowKey[] = "osdos_system_show";

// What a game is started with.
struct Launch {
    QString core;
    // Which core it is. TAD reComp's reads a game's buttons by number on a
    // plain RetroPad (B, A, Y: Button 1 to 3), as FinalBurn Neo's Classic
    // types do, and has no 6-Button Panel: an arcade panel's and Arcade
    // Buttons' binds are numbered for it, off line and online alike, and no
    // remap file is written (remapText()).
    Core    coreKind = Core::FbNeo;
    QString content;          // the set's file
    QString config;           // the retroarch.cfg written for it (configText())
    QString log;              // where RetroArch logs this run
    QString systemDir;        // FinalBurn Neo's BIOS sets in its fbneo
    QString saveDir;          // NVRAM and high scores, in its fbneo
    QString stateDir;
    QString configDir;        // the core's options
    bool    console = true;   // a Linux console, not a desktop: KMS, udev, ALSA
    bool    sound = true;
    // On the console, the ALSA device RetroArch plays through where Settings
    // → Sound → Audio Output gives a device that ALSA's default on its card
    // doesn't reach (AudioOutput::alsaDevice(): a PC's HDMI,
    // "hdmi:CARD=PCH,DEV=0"); "" for ALSA's default, on the card ALSA_CARD
    // names.
    QString soundDevice;
    // Settings → Arcade → Emulator Video: the picture's shape in the
    // screen's pixels where they aren't square (viewportAspect()), 0 for the
    // core's on square ones; and its lines drawn whole where they fit.
    double  aspect = 0;
    bool    integerScale = false;
    // Settings → Screen → Rotation on its side: the picture turned by so many
    // quarter turns anticlockwise (video_rotation) to stand upright on it,
    // 1 for a monitor turned right, 3 for one turned left; aspect is then
    // the turned picture's.
    int     rotation = 0;
    // Game Picture on Fit to Screen: the picture stretched over the whole
    // screen, whatever its shape (aspect_ratio_index 24, Full), aspect and
    // integerScale aside.
    bool    fill = false;
    // The credits bought on the Arcade screen, put in by OSD/OS through
    // RetroArch's network RetroPad on this UDP port, player 1's
    // (network_remote_base_port; coinDown(), remotePadMessage()), off line
    // only; 0 for none.
    quint16 coinPort = 0;
    // Each player's controller, as reservedDevice() makes it: "" for none.
    // Preferred for its player (reservation type 1): matched by vendor and
    // product where RetroArch knows them (padsByVendor, kPadsByVendor), else
    // by name; a pad it doesn't match takes the first port free.
    QStringList pads;
    bool padsByVendor = true;
    // The joypad drivers the program has (readFeatures(),
    // readMachOLibraries()); none known, as by default, plays on SDL2's. On
    // mfi's (joypadFor()) every bind is written in its numbers (mfiBind()),
    // and no pad is kept for a player: mfi names every pad alike ("mFi
    // Controller", with no vendor or product) and gives them to the players
    // in the order macOS does, four at most.
    JoypadDrivers joypads;
    // Which players' controllers are arcade panels, a JAMMA board's sticks:
    // the cabinet's rows of buttons as FinalBurn Neo's 6-Button Panel has
    // them (configText()'s binds, remapText()'s device), off line only.
    QList<bool> panels;
    // Each player's Arcade Buttons as RetroArch binds them
    // (controllers::ArcadeBinds::retroarch: Button 1 to 8, Coin and Start,
    // "" for none), empty for a player who has none: off line, on FinalBurn
    // Neo's 6-Button Panel where it has Button 1 to 6, in place of a panel's
    // or the Standard Gamepad's.
    QList<QStringList> arcade;
    // Whether the game has five buttons or more (ArcadeBackend::manyButtons()):
    // online on the Panel layout, a player on Engine's keeps the panel's own
    // rows then, and Classic's numbered buttons else (kClassicOnPanel).
    bool manyButtons = false;
    // Where RetroArch looks for remap files (coreRemapPath()).
    QString remapDir;
    // Whether a file of the user's own sets the controllers over OSD/OS's
    // (userRemap(), overridesInput()): a remap file RetroArch loads in place
    // of OSD/OS's, which then never gives a player FinalBurn Neo's 6-Button
    // Panel, or a config override over this config. Played alone, or hosted,
    // every player's binds are then ones that don't need that panel: an
    // arcade panel's under Classic types (kArcadePanelClassic), a pad's the
    // Standard Gamepad's, Arcade Buttons only where they are numbered (TAD
    // reComp's core). Joining, the host's types decide, as without.
    bool    userInput = false;
    // Where it reads the core's info file (coreInfoPath()).
    QString infoDir;
    // RetroAchievements: the account, signed in with its token, or with its
    // password for RetroArch to swap for one (it saves the token on exit).
    QString achievementsUser;
    QString achievementsToken;
    QString achievementsPassword;
    // Online play: hosting through a relay (netplay_mitm_server), hosting
    // on the local network alone (LanHost, LAN Play), or joining a room as
    // the lobby gives it (Join) or a host on the local network (LanJoin).
    enum class Netplay { None, Host, LanHost, Join, LanJoin } netplay = Netplay::None;
    // How a game hosted on the local network keeps its machines together
    // (configText(), where why): the host alone plays the game and every
    // machine joining follows it (Follow), or each plays ahead on a guess of
    // the others' buttons and corrects itself (Predict). It is the host's
    // to say: RetroArch hands a host's way to every machine joining.
    enum class LanSync { Follow, Predict } lanSync = LanSync::Follow;
    QString nickname;
    QString relay;            // "nyc", "madrid", "saopaulo", "singapore", "chuncheon"
    QString joinAddress;      // RetroArch's --connect: "address|port" or "address|port|session"
    // The game's password (netplay_password), "" for none: the one a host
    // asks of the machines joining, or the one typed for a room joined. In
    // the config alone, which goes after the game, never on the command
    // line nor in a log (passwordProblem()).
    QString password;
    // The game's ports this machine's players take, portsFrom and as many as
    // ports (netplay_request_device_pN), its player 1 the first of them; none
    // (ports 0) leaves RetroArch to its own: one port, the first free.
    int     portsFrom = 0;
    int     ports = 0;
    // Settings → Arcade → Emulator Video → Frame Buffers: how many frames
    // RetroArch's console video (KMS) keeps queued for the screen
    // (video_max_swapchain_images), 0 for RetroArch's own (3):
    // swapchainImages().
    int     swapchainImages = 0;
    // Settings → Arcade → Sound Buffer: the sound's buffer in milliseconds
    // (audio_latency) and its resampler's quality (audio_resampler_quality),
    // 0 and -1 for RetroArch's own: soundTuning().
    int     audioLatency = 0;
    int     resamplerQuality = -1;
    // On the console, the display mode the game asks for (gameMode()):
    // video_fullscreen_x and _y, and the refresh its KMS context picks the
    // closest mode of that size by (video_refresh_rate); none (an empty
    // size) for the mode RetroArch takes by itself.
    QSize   modeSize;
    int     modeRefresh = 0;
    // On a video mode of the game's own (Game's Own Mode), the config laid
    // over this one (ownModeConfigText(), RetroArch's --appendconfig); ""
    // for none, as for every game the mode wasn't set for.
    QString ownModeConfig;
    // Settings → Arcade → Show Ping: over the network, each peer's ping on
    // the screen (netplay_ping_show).
    bool    pingShown = false;
    // Settings → Arcade → Show Stats: RetroArch's frame rate (fps_show),
    // with the machine's state after it in OSD/OS's own RetroArch
    // (kSystemShowKey). Played alone without RetroAchievements it is drawn
    // as RetroArch's message text, top left inside the overscan, sized for
    // the screen (screenSize, or modeSize): configText().
    Stats   stats = Stats::Off;
    QSize   screenSize;
    // Online, the controller types every port plays with. RetroArch gives
    // every machine the host's, port by port, and a machine's players find
    // their pads only among ports of one kind (its pad n drives the n-th of
    // its ports of that kind), so a host sets one kind for all six: Classic,
    // RetroArch's own, as a plain RetroArch host has them; or Panel, FinalBurn
    // Neo's 6-Button Panel, a host with an arcade panel's players
    // (hostLayout()), which its OSD/OS tells the machines joining before
    // their ports (claimLayout()). The binds follow it: a panel's player on
    // kArcadePanel under Panel, on kArcadePanelClassic under Classic; a pad's
    // Arcade Buttons under Panel alone. Off line each player has their own
    // (onPanel()), whatever this says.
    enum class Layout { Classic, Panel } layout = Layout::Classic;
};
// Whether a game is hosted (Host, LanHost), rather than joined or played alone.
constexpr bool hosts(Launch::Netplay netplay) {
    return netplay == Launch::Netplay::Host || netplay == Launch::Netplay::LanHost;
}
// The layout a host plays an online game with: Panel where one of its
// players is on an arcade panel (panels) or has Arcade Buttons (arcade),
// unless the game plays five or six players at once (players; 0 where not
// known), where one machine may bring more than the Panel layout's ports
// (kPanelPorts): Classic then, as without a panel. On the local network (lan),
// where every machine joining is OSD/OS, Panel whatever the host's players
// have, so that each machine's players play by their own settings.
Launch::Layout hostLayout(const QList<bool> &panels, const QList<QStringList> &arcade, int players, bool lan);
// Emulator Video → Frame Buffers (choice: "Auto", "Two", "Three"; "" is
// Auto) for Launch::swapchainImages, on a console (KMS, Launch::console)
// alone: RetroArch's own three queue a frame without waiting for the screen
// to take the one before, so a frame is shown a refresh later than with
// two. Auto is two on a Raspberry Pi 5, and RetroArch's own on a Pi 4 (whose
// late frame would become a missed refresh with two) and on any other
// machine; Two is two on any console; Three, and every desktop, RetroArch's
// own (0).
int swapchainImages(board::Family family, bool console, const QString &choice);
// Sound Buffer (choice: "Auto", "RetroArch's"; "" is Auto) for
// Launch::audioLatency and Launch::resamplerQuality: Auto is a 48 ms buffer
// on a Raspberry Pi 5 and every other machine, 64 ms (RetroArch's own) and
// the resampler's Lower quality (2, one below RetroArch's Normal on an
// aarch64 build) on a Pi 4; RetroArch's leaves both to RetroArch, for a
// machine whose sound crackles with Auto.
struct SoundTuning {
    int latency = 0;          // 0: RetroArch's own (64 ms)
    int resamplerQuality = -1; // -1: RetroArch's own
};
SoundTuning soundTuning(board::Family family, const QString &choice);
// The relay a game hosted online goes through when Relay Server has nothing
// saved: the nearest of those RetroArch offers (Launch::relay's names) to the
// IANA time zone the system is set to ("Europe/Madrid"): Europe and Africa
// Madrid, South America São Paulo, the rest of the Americas New York, Korea
// and Japan Chuncheon, the rest of Asia and Oceania Singapore; New York for a
// zone that says no place (UTC) or none.
QString relayForTimeZone(const QString &zone);
// The advice Host LAN Game gives for this machine: under LAN Sync's Smooth
// (follow), where the host plays the game for everyone and every hitch of
// its own or of its link reaches every screen, a Raspberry Pi 4 or a machine
// whose way to the local network is Wi-Fi (overWifi) is told that "The
// fastest machine on a cable should host"; "" for any other, and under
// Responsive.
QString hostAdvice(bool follow, board::Family family, bool overWifi);
// The display mode a game asks for on a Raspberry Pi's console (KMS) where
// the one the app runs in is too big or too slow for it: a screen larger
// than 1920x1080 (a 4K TV, where a Pi 5 would draw every frame at 2160p and
// a Pi 4 may run at 30 Hz), or one of 1280x720 or more slower than 50 Hz,
// whose connector lists 1920x1080 (connectorModes: its sysfs "modes" file's
// lines, "1920x1080", "1920x1080i", "3840x2160"): 1920x1080 at 60 Hz.
// Nothing for a tube's mode (a CRT's 240p, 480i or 576i, JAMMA, SCART),
// a 1080p screen of 50 Hz or more, a size not known, or a connector without
// that mode: the game takes the mode it takes today.
struct GameMode {
    QSize size;
    int refresh = 0;
};
std::optional<GameMode> gameMode(const QSize &screen, double refresh, bool tube, const QStringList &connectorModes);
// The retroarch.cfg for a game: everything RetroArch would otherwise take
// from a desktop's defaults, for a console with the menus' controllers.
QString configText(const Launch &launch);
// Why a game's password (Launch::password) can't go to RetroArch as it was
// typed: a quote or a line's end, which a value of its config can't hold
// (quoted() would leave them out, and the host would never take what was
// typed); "" where it can.
QString passwordProblem(const QString &password);
// The config laid over it for a game on a video mode of its own
// (Launch::ownModeConfig), which OSD/OS has set and RetroArch keeps
// (osdos_keepmode): the screen's refresh rate as that mode's (rate: the
// kernel's, from its pixel clock in kHz), so that RetroArch, which plays a
// frame for each of the screen's, stretches neither the game's time nor its
// sound; no mode asked for of its own (video_fullscreen_x and _y 0, the size
// it finds; no refresh-rate switch, no CRT SwitchRes); the picture's shape in
// the mode's pixels (aspect, viewportAspect() for the mode's size) with the
// game's lines whole, or over the whole screen (fill, Fit to Screen); and no
// smoothing between the game's pixels.
QString ownModeConfigText(double rate, double aspect, bool fill);
// A mode's refresh rate as the kernel makes it: its pixel clock counted in
// whole kHz (drmModeModeInfo's), over its totals.
double kernelRefresh(const modetest::ModeLine &mode);
// RetroArch's arguments: the core, the config, the log and the game.
QStringList arguments(const Launch &launch);
// The remap file RetroArch loads with a core from remapDir: the core's own,
// by its name (kCoreName's, kLanCoreName's, kTadCoreName's).
QString coreRemapPath(const QString &remapDir, Core core = Core::FbNeo);
// Its text: off line, each player on an arcade panel, or with Arcade Buttons,
// on FinalBurn Neo's 6-Button Panel, its controller type for such a panel;
// hosting on the Panel layout, every port on it, the machines joining taking
// the host's types; "" for none, when no file is needed (joining: the host's
// types come with the connection; TAD reComp, which has the RetroPad alone;
// a file of the user's own setting the controllers, Launch::userInput).
QString remapText(const Launch &launch);
// Whether the remap file at path is OSD/OS's to write over or remove: there
// is none, or remapText() wrote it. One saved from RetroArch's menu (Save
// Core Remap File) or put there by hand is the user's, loaded as it is.
// With text, what OSD/OS's holds ("" for none, or the user's), so that one
// as it is to be isn't written again.
bool ownsRemap(const QString &path, QString *text = nullptr);
// The remap files RetroArch looks for with a game, in its order: the game's
// own (<core name>/<the content's name>.rmp), its folder's (<core
// name>/<the folder's name>.rmp), then the core's (coreRemapPath()). It
// loads the first there and no other.
QStringList remapPaths(const QString &remapDir, Core core, const QString &content);
// Of those, the one RetroArch loads where it is the user's own (one OSD/OS
// didn't write, ownsRemap()): "" where it loads OSD/OS's or none.
QString userRemap(const QString &remapDir, Core core, const QString &content);
// The config overrides RetroArch lays over the config it is started with
// (configText()'s), saved from its menu in configDir (rgui_config_directory):
// the core's (<core name>/<core name>.cfg), the game's folder's and the
// game's own, each over the ones before, as it lays them.
QStringList overridePaths(const QString &configDir, Core core, const QString &content);
// Whether an override's text sets anything of the controllers: a key of
// RetroArch's input (input_..., the binds, the joypad driver, the
// controller types) or whether remap files are loaded (auto_remaps_enable).
bool overridesInput(const QString &text);
// FinalBurn Neo's core options file in configDir, where RetroArch keeps a
// core's options (<core name>/<core name>.opt, global_core_options off), and
// its text with the option RetroAchievements' hardcore mode wants: RetroArch
// pauses hardcore while a core option it disallows is set ("Hardcore paused.
// Setting not allowed: fbneo-allow-patched-romsets=enabled"), and FinalBurn
// Neo's default allows patched sets. withHardcoreOptions() sets that line, or
// adds it, and leaves the rest of the text as it is: the same text back when
// nothing is to change. ownOptionsPaths() are the two RetroArch reads over
// it where they exist, saved from its menu: the game's own (<core name>/<the
// content's name>.opt) and its folder's (<core name>/<the folder's name>.opt),
// in the order it looks for them.
QString coreOptionsPath(const QString &configDir);
QStringList ownOptionsPaths(const QString &configDir, const QString &content);
QString withHardcoreOptions(const QString &text);
// Over the network, the core's options both machines play with alike, in a
// file of OSD/OS's own in configDir that RetroArch reads in place of the
// user's (configText(): global_core_options on, core_options_path,
// game_specific_options off), written anew before each such game: every
// option that changes how a game runs at FinalBurn Neo's own default, as a
// plain RetroArch has them (the CPUs' speed, the frame rate, frame skip, the
// sound's rate and filters, SOCD, the Neo Geo's mode and memory card, the
// diagnostic input), but high scores and patched sets off, whose files no
// two machines share; the game's DIP switches, cheats, IPS patches and ROM
// data not written, so at their defaults. Of the user's own options
// (userOptions, the text of their file, coreOptionsPath()), only those that
// change nothing but this machine's picture: vertical mode, 32-bit colour and
// the light gun's crosshair.
// On TAD reComp's core, whose options are the board's DIP switches
// (tadrecomp_dip_N), none: each at its default, the first of its choices, on
// every machine.
// On OSD/OS's own core for the local network (Core::Lan), where every machine
// is an OSD/OS, the diagnostic input is off: FinalBurn Neo counts how long
// START is held in every frame it runs, the ones netplay plays again too,
// and keeps that count out of netplay's states, so a machine that played
// more frames again would open the game's test menu on another frame than
// the rest, or alone; and a player who holds START to come in would put
// everyone in it.
QString netplayOptionsPath(const QString &configDir);
QString netplayOptionsText(const QString &userOptions, Core core = Core::FbNeo);
// The core's info file, which RetroArch looks for in infoDir by the core's
// file's name (fbneo_libretro.info; lanCorePath()'s osdos_lan_libretro.info;
// tadCorePath()'s tadrecomp_libretro.info), and the text OSD/OS writes in it before each
// game: what libretro's own information on the core says that RetroArch acts
// on, above all that its states come out the same on every machine, without
// which RetroArch neither hosts nor joins a game with it ("Core does not
// support netplay").
QString coreInfoPath(const QString &infoDir, Core core = Core::FbNeo);
QString coreInfoText(Core core = Core::FbNeo);

// What a run's log says (RetroArch's own, -v --log-file). Over the network,
// hosting or joining (hosting says which), netplayFailure is why RetroArch
// couldn't, after which it played the game alone, and hostLeft that, joining,
// it was connected and the host left the game (NetplayLog).
// How a game over the network went, as RetroArch's log says it, for one line
// in the app's log as it ends (ArcadeBackend: "arcade: network game: ..."):
// the peers and their ping, as RetroArch logs each player joining ("ann has
// joined as player 2 (ping: 14 ms)", "You have joined with input devices 2,
// 3 (ping: 23 ms)": the host's, joining); the clients that left; the lines
// on stalls, catch-ups and savestates (RetroArch 1.20 logs those only in a
// debug build, so taken loosely, by those words, for a RetroArch that does),
// CRC mismatches, desyncs, pauses and netplay errors; and RetroAchievements:
// whether the account signed in, or why not, and its lines saying hardcore
// was paused, disabled or not active (taken loosely, by those words on a line
// of [RCHEEVOS] or of hardcore), three at most.
class NetplaySummary {
public:
    void read(const QString &line);
    QString text() const;
    QStringList peers() const { return m_peers; }
    int left() const { return m_left; }
    int crcMismatches() const { return m_crc; }
    int desyncs() const { return m_desync; }
    QStringList hardcore() const { return m_hardcore; }

private:
    QStringList m_peers;
    int m_left = 0;
    int m_stalls = 0;
    int m_catchUps = 0;
    int m_savestates = 0;
    int m_crc = 0;
    int m_desync = 0;
    int m_paused = 0;
    int m_errors = 0;
    bool m_achievementsSeen = false;
    bool m_signedIn = false;
    QString m_loginFailure;
    QStringList m_hardcore;
};

struct Run {
    NetplaySummary netplay;       // over the network: how it went
    bool logged = false;          // there was a log to read
    bool started = false;         // the core started the game (startedLine())
    QStringList missing;          // files it needed and found none of
    QString loginFailure;         // why RetroAchievements didn't take the account
    QString netplayFailure;       // why it couldn't host or join the game
    bool hostLeft = false;        // joined, the host left the game
    QString error;                // RetroArch's last error line
    QString coreError;            // the core's last ("[libretro ERROR] ...")
};
Run readLog(const QString &path, bool hosting = false, Core core = Core::FbNeo);
// RetroArch's log of a game over the network, read a line at a time as it is
// written (ArcadeBackend::watchNetplay()) or once the game is over
// (readLog()): what ends the game. failure() is why RetroArch couldn't host or
// join it (netplayFailure() of its netplay errors), after which it plays on
// alone; "" until then. hostLeft() is that, joining, it was connected to the
// host ("Connected to") and the connection has ended since ("Netplay
// disconnected"): the host left the game, or stopped answering for 10 s.
// RetroArch 1.20 plays on alone then too, and unthrottled, had it been
// catching up with the host as it hung up: its catch-up's state is never
// undone. A joiner's errors once it is connected end nothing; its connection
// ending before then is a join that failed, why the last error before it.
class NetplayLog {
public:
    explicit NetplayLog(bool hosting = false) : m_hosting(hosting) {}
    void read(const QString &line);
    QString failure() const { return m_failure; }
    bool hostLeft() const { return m_hostLeft; }

private:
    bool m_hosting;
    bool m_connected = false;
    bool m_hostLeft = false;
    QStringList m_errors;
    QString m_failure;
};
// A line of the log that is one of RetroArch's netplay errors ("[ERROR]
// [Netplay] ..."): what it says, its full stop dropped; nothing for any other
// line.
std::optional<QString> netplayError(const QString &line);
// Of a run's netplay errors so far, in order (netplayError()), why RetroArch
// couldn't host or join the game, after which it says so once on its screen
// and plays on alone; "" while nothing has ended the game. Joining, the host
// not reached or the handshake refused (another core, an old RetroArch, the
// host full, the password, a ban, what the host sent not received) ends it by
// itself. Hosting, only "Failed to initialize netplay" does, which every start
// that fails ends in, and the failure is the most telling line before it (the
// port, the sockets, the relay, the core): a port missed over IPv6 is logged
// too, and then bound over IPv4. A warning (versions, CRCs), a client a host
// turns away, input out of order and a peer that leaves let the game go on.
QString netplayFailure(const QStringList &errors, bool hosting);
// Whether a sign-in failure (Run::loginFailure) is RetroAchievements turning
// the account down, a password or a token it doesn't take, rather than not
// being reached ("No response from server"), which leaves a token as it is.
bool loginRefused(const QString &failure);
// The token RetroArch saved in a config it wrote back on exit; "" for none.
QString savedToken(const QString &configPath);

// The RetroAchievements account checked as it is signed in (Settings →
// Arcade → RetroAchievements Account), not at the next game: RetroArch, with
// no picture, sound or controllers, runs OSD/OS's sign-in core
// (osdos_signin_libretro, src/modules/arcade/signin) on a file no game is
// of. It signs in with the password as it would at a game, then finds no
// game, so no session of one is started; and on exit it saves the token in
// the password's place, as after a game.
struct SignIn {
    QString core;             // osdos_signin_libretro.so
    QString content;          // the file it opens, <dir>/sign-in.osdos
    QString config;           // the retroarch.cfg written for it
    QString dir;              // where it keeps what it writes
    QString user;
    QString password;
};
QString signInConfigText(const SignIn &signIn);
// The core, the config and the file; its log to its output (-v), read as it
// comes.
QStringList signInArguments(const SignIn &signIn);
// What a line RetroArch printed says of the sign-in: nothing (None), that it
// signed in, or that it was refused, why in failure ("Invalid User/Password
// combination. Please try again"), or that RetroAchievements didn't answer.
enum class SignInLine { None, SignedIn, Failed, Unreachable };
SignInLine readSignInLine(const QString &line, QString *failure);

// A room the netplay lobby lists (lobby.libretro.com/list), or a host on the
// local network answers with (readLanAnswer()), of any core; one FinalBurn
// Neo or TAD reComp hosts is joined at joinAddress. What anyone hosting wrote, so taken
// only as it can be shown or used: names without markup and cut short, a
// set's name, a CRC of eight hex digits, an address, a port and a session.
struct Room {
    int     id = 0;
    QString game;             // its set (or a TAD reComp mod, tadModOf()): game_name, the file's name in lower case; "" for a name that can't be one
    QString rom;              // game_name as its host has it, its file's name, 64 characters at most
    QString crc;              // game_crc, in capitals; "" for none
    QString core;             // core_name: "FinalBurn Neo", "Snes9x"
    QString coreVersion;
    QString subsystem;        // the core's subsystem it plays in, "" for none
    QString retroarch;        // retroarch_version, the host's
    QString frontend;         // the host's system: "win32 x64", "unix ARMv8"
    QString host;             // who hosts it, 32 characters at most
    QString country;          // its two letters, "" for none
    QString joinAddress;      // RetroArch's --connect: through the relay when it is relayed
    QString relay;            // the relay it goes through ("us-east1"), "" for a room reached straight
    QDateTime created;        // when it was hosted; invalid where the lobby doesn't say
    int     players = -1;     // playing in it, -1 where the lobby doesn't say
    int     spectators = -1;
    bool    password = false;
    bool    spectatePassword = false;
    // Whether its host asks for a password as it is joined: with one to
    // play (password), and with one to watch alone (spectatePassword) too,
    // as RetroArch asks every machine joining such a host for one.
    bool    asksPassword() const { return password || spectatePassword; }
    bool    connectable = true;   // as RetroArch's menu reads it: unless the lobby says not
    // Reached straight at an address that isn't one on the internet
    // (isPublicAddress()): one inside a network, which a public list has no
    // business sending anyone to. Never joined; joinAddress "".
    bool    insideAddress = false;
    // One RetroArch joins with FinalBurn Neo or TAD reComp: its core,
    // connectable, hosted in a RetroArch the menu lists rooms of (1.9.1 on),
    // for a set, at an address.
    bool    joinable = false;
    // A recomp engine's game an OSD/OS announces on the local network
    // (recompnet::Announcement), the room made of it as of RetroArch's: the
    // engine's id ("" for a room of RetroArch's), game the set its host
    // plays from, rom its program's id, coreVersion the project's version,
    // players those a match of it is for; whether its host lets viewers
    // in, and whether its match is under way.
    QString engine;
    bool    watchable = false;
    bool    playing = false;
};
// Every room the lobby lists, newest first: the newest thousand of an answer
// with more. Empty for an answer that isn't the lobby's.
QList<Room> readWholeLobby(const QByteArray &json);
// Of them, those FinalBurn Neo or TAD reComp hosts that can be joined (joinable).
QList<Room> readLobby(const QByteArray &json);

// The frames of input latency a game over the network plays with where its
// machines play ahead on a guess (configText(), where why): on the local
// network (Launch::LanSync::Predict) one for every machine and up to
// kLanInputLatencyRange more for one that can't keep up otherwise; online,
// hosted here (Launch::Netplay::Host), two, which the machines joining take
// from the host, and up to kOnlineInputLatencyRange more for such a machine.
inline constexpr int kLanInputLatencyFrames = 1;
inline constexpr int kLanInputLatencyRange = 3;
inline constexpr int kOnlineHostInputLatencyFrames = 2;
inline constexpr int kOnlineInputLatencyRange = 4;

// LAN Play, RetroArch's netplay on the local network: a host that isn't
// relayed answers a query broadcast to its port (lanQuery()) with what it
// plays, a packet of kLanAnswerSize bytes (RetroArch's struct ad_packet).
constexpr quint16 kLanPort = 55435;
constexpr int kLanAnswerSize = 688;
QByteArray lanQuery();
// A host's answer, from address, as a room: what it plays, who hosts it, and
// where it is joined, address and the port it gives; its id 0, joinable as a
// lobby's room of FinalBurn Neo's is, on that core, OSD/OS's LAN core or TAD
// reComp's (coreNamed()). Nothing for a packet that isn't one.
std::optional<Room> readLanAnswer(const QByteArray &packet, const QString &address);
// Whether an IPv4 address (a number) is one RetroArch answers queries from:
// 10/8, 172.16/12 or 192.168/16.
bool isLanAddress(quint32 ipv4);
// Whether an answer from address is taken: from a host on the local network,
// as RetroArch takes them (isLanAddress()), or from this machine.
bool isLanSender(const QHostAddress &address);
// Whether address, as the lobby gives a room reached straight, is one on the
// internet that the room can be joined at: an IP address (no name), and not
// one inside a network (a private one, isLanAddress(), or IPv6's unique local
// fc00::/7), this machine's (127/8, ::1), a link's own (169.254/16,
// fe80::/10), a carrier's shared ones (100.64/10), none (0/8, ::), or a
// multicast, reserved or broadcast one (224/3, ff00::/8).
bool isPublicAddress(const QString &address);

// Six players over the network, a host's and each joiner's together.
// RetroArch gives the machine hosting port 1 and each machine joining one
// port, the first free, unless a machine asks for its ports by number
// (Launch::portsFrom): the ports its players drive in order, its player 1
// the first asked for. Online a host asks for ports 1 to its players' count
// (localPorts(), one fewer than the game plays at once at most, so that a
// machine joining has a port). On the local network, on OSD/OS's LAN core
// (lanCorePath()), every controller of every machine takes a port, and the
// core seats a port's player as they first press COIN or START; on
// FinalBurn Neo's own core every machine takes one port, its player 1's, so
// that the players take the game's ports in the order their machines come
// in, as a machine can't take another once it plays (RetroArch's host drops
// a machine already playing that asks for more). There the host asks for
// its ports from 1 and its OSD/OS keeps count of the ports the machines
// joining take (PortClaims): each OSD/OS joining asks it, at kLanClaimPort,
// for its ports (claimQuery()) and is answered with them (claimAnswer()),
// none when the game has none left; one leaving gives its ports back
// (claimRelease()). A host that doesn't answer, RetroArch alone
// or an older OSD/OS, leaves a joiner to RetroArch's first free port.
// Before the port, a host says the layout it plays with (claimLayout(),
// Launch::layout), which an older OSD/OS doesn't: Classic then.
constexpr quint16 kLanClaimPort = 55436;
// The ports a game is played on at most: FinalBurn Neo's six-player games,
// as many as the players the menus have controllers for.
constexpr int kMostPorts = 6;
// The ports one machine's players take at most on the Panel layout.
// RetroArch 1.20 sends a machine's input for a frame in one packet of 16
// words, 4 of them its header, and a 6-Button Panel's port takes 3 (its
// buttons and two sticks, an analog device's), a Classic port 1: a fourth
// panel port's input is left out, the packet comes short, and the host
// drops the machine ("NETPLAY_CMD_INPUT received an unexpected payload
// size"), after which each plays on alone, deaf to the other. A game of at
// most four players never needs more of one machine (hostPorts() leaves the
// others one port at least); one of five or six is played on Classic
// (hostLayout()).
constexpr int kPanelPorts = 3;
// The ports one machine's players take at most on a layout.
constexpr int mostPortsOn(Launch::Layout layout) {
    return layout == Launch::Layout::Panel ? kPanelPorts : kMostPorts;
}
// How many ports a machine's players take: up to the last player with a
// controller (the players' GUIDs, controllers::playerGuids()), one at least.
int localPorts(const QStringList &guids);
// The ports a machine joining is given: the first and how many; none as
// { 0, 0 }.
struct PortRange {
    int first = 0;
    int players = 0;
};
QByteArray claimQuery(int players);
QByteArray claimAnswer(const PortRange &ports);
QByteArray claimRelease();
QByteArray claimLayout(Launch::Layout layout);
// What a packet says: a query for so many ports (1 to kMostPorts), an answer
// giving the first and how many (within kMostPorts, or none), a release, or
// the host's layout; nothing for a packet that isn't one.
std::optional<int> readClaimQuery(const QByteArray &packet);
std::optional<PortRange> readClaimAnswer(const QByteArray &packet);
bool isClaimRelease(const QByteArray &packet);
std::optional<Launch::Layout> readClaimLayout(const QByteArray &packet);

// A host's count of the ports taken: its own, 1 to own, and each joiner's
// by its address, within the game's ports (most), each joiner's players no
// more than each (on OSD/OS's LAN core as many as the layout takes of a
// machine, mostPortsOn(); on FinalBurn Neo's own, one, whatever an older
// OSD/OS joining asks for). A joiner is given the first run
// of free ports that takes all its players, else the first free port and
// what follows it; one asking again is given its ports anew, and one leaving
// gives them up.
// A joiner whose release is lost (a dropped datagram, a machine that
// crashed or lost its Wi-Fi) gives nothing back, so the host also drops a
// claim by what it sees of RetroArch's connections (expire()): one whose
// address has been seen connected and no longer is, and one never seen
// connected once it is grace old, the time a machine takes to start the
// game and connect.
class PortClaims {
public:
    void reset(int own, int most = kMostPorts, int each = kMostPorts);
    // The joiner's ports, none ({ 0, 0 }) when none is left (or no player),
    // claimed at now (ms on any clock expire() is given too).
    PortRange claim(const QString &address, int players, qint64 now = 0);
    void release(const QString &address);
    // The claims dropped, by address, given the addresses RetroArch's
    // netplay port has a connection from now (connected).
    QStringList expire(const QSet<QString> &connected, qint64 now, qint64 grace);
    // Whether a claim hasn't been seen connected yet: one expire() would
    // drop once it is old enough.
    bool awaiting() const;
    bool empty() const { return m_claims.isEmpty(); }
    int own() const { return m_own; }
    int most() const { return m_most; }
    int each() const { return m_each; }

private:
    struct Claim {
        QString address;
        int first = 0;
        int players = 0;
        qint64 since = 0;
        bool seen = false;
    };
    bool taken(int port) const;
    int m_own = 0;
    int m_most = kMostPorts;
    int m_each = kMostPorts;
    QList<Claim> m_claims;
};

// The IPv4 addresses with an established TCP connection to localPort on
// this machine, from Linux's /proc/net/tcp or /proc/net/tcp6 (an IPv4
// peer of an IPv6 socket as ::ffff:a.b.c.d), or from `netstat -an`'s
// output on macOS and the BSDs ("192.168.1.5:55435" or "192.168.1.5.55435"
// for the local address, the peer's after it; Windows' form too, though
// Windows' are read from its own tables, as its netstat names the state in
// the system's language: LanRooms).
QSet<QString> procNetPeers(const QByteArray &table, quint16 localPort);
QSet<QString> netstatPeers(const QByteArray &output, quint16 localPort);
// Whether a line of a host's RetroArch log says a client has left
// (netplay_hangup(): "\"<nick>\" has disconnected", or "A netplay client has
// disconnected" for one without a name).
bool isClientHangup(const QString &line);

// A libretro core as it describes itself (retro_get_system_info): its name
// and version ("v1.0.0.03 6e7c2a1"), the version the lobby says a room's
// host plays in.
struct CoreInfo {
    QString name;
    QString version;
};
// The core at path, loaded in this process and asked to describe itself, no
// other function of its called (what it does as it loads, and as the
// process ends, still runs). Empty, with why in error, for a file that isn't
// one. For a copy of the app run with --core-info <path> (main.cpp), which
// prints it, so that a core that can't be loaded takes nothing else down.
CoreInfo loadCoreInfo(const QString &path, QString *error);
// What that copy printed ("name=…", "version=…" lines), taken as the
// lobby's names are: no markup and cut short, so the two can be compared.
CoreInfo readCoreInfo(const QByteArray &output);
// RetroArch's version as `retroarch --version` prints it ("Version: 1.19.1
// (Git 5a4f9b2)", an older one's "-- v1.9.0 --"); "" for none.
QString readVersion(const QByteArray &output);
// The version of the Mac app program is the executable of, or a link to
// (<name>.app/Contents/MacOS/<program>), as its Info.plist gives it
// (CFBundleShortVersionString, "1.22.2"): RetroArch.app opens as an app
// before it reads its arguments, so isn't asked. Nothing for a program
// outside an app; "" for an app whose Info.plist doesn't say.
std::optional<QString> bundleVersion(const QString &program);

// RetroAchievements' hash of an arcade game (rcheevos' RC_CONSOLE_ARCADE):
// the MD5 of its file's name without the extension, as it is written.
QString achievementsHash(const QString &fileName);

} // namespace libretro
