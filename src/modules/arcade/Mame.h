#pragma once
#include <QByteArray>
#include <QFileInfo>
#include <QHash>
#include <QList>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QXmlStreamReader>

// What the Arcade module asks of MAME and makes of its answers, with no
// process of its own, so tests/arcade_test.cpp can drive it; and where MAME
// and its plugins are, for the High Scores module too.
namespace mame {

// MAME's program: <data>/bin/mame (one of the user's own, as yt-dlp's
// drop-in is), else mame on the PATH, else Debian's /usr/games/mame, which a
// systemd service's PATH leaves out, the BSDs' and Homebrew's; on Windows
// the one Settings → Arcade → MAME downloaded (downloadedMame()), a MAME
// folder beside OSD/OS, or where its builds are commonly unpacked; on Linux
// last, Flathub's (kFlatpakId), by the launcher Flatpak exports for it. ""
// for none.
QString programPath(const QString &dataRoot);
inline constexpr char kFlatpakId[] = "org.mamedev.MAME";
// Where Settings → Arcade → MAME puts mamedev's build on Windows:
// <data>/arcade/mame/mame.exe, its own folders (plugins, hash, bgfx…)
// beside it as the build has them.
QString downloadedMame(const QString &dataRoot);
// The plugins folder of that MAME, with the hiscore plugin in it: beside the
// program as installed (Debian's /usr/games/../share/games/mame/plugins,
// Homebrew's bin/../share/mame/plugins, or a plugins folder of its own),
// else Debian's own; Flathub's in its own files (share/mame/plugins, which
// its sandbox sees as /app/share/mame/plugins: flatpak::insidePath()). ""
// when there is none.
QString pluginsFolder(const QString &program);

// A DIP switch, as -listxml has it: its port's tag, its bits (mask), the
// value it is set to on the board (its default) and each of its settings,
// a name and the bits, in MAME's order.
struct Dip {
    QString tag;           // the port's: ":DSW1"
    int     mask = 0;
    int     defaultValue = 0;
    QList<QPair<QString, int>> values;
    // One with more than a setting to choose from.
    bool isValid() const { return !tag.isEmpty() && mask != 0 && values.size() > 1; }
    // The setting of that name, or the default.
    int valueOf(const QString &name) const;
    QString defaultName() const;
};

// Whether a DIP switch's name is a game's difficulty, as boards name it:
// "Difficulty", "Game Difficulty", "Difficulty Level".
bool isDifficulty(const QString &dipName);

// A machine as -listxml describes it: what the game list shows and sorts by.
struct Machine {
    QString name;          // its short name, its set's: "pacman"
    QString description;   // "Pac-Man (Midway)"
    QString year;          // "1980", or "198?" or "1980?" where MAME isn't sure
    QString manufacturer;  // "Namco (Midway license)"
    QString cloneOf;       // its parent's short name, for a clone
    QString sourceFile;    // its driver's source: "capcom/cps1.cpp" (MAME before 0.229: "cps1.cpp")
    QString status;        // its driver's: "good", "imperfect" or "preliminary"
    int     players = 0;   // as many as play at once
    int     rotate = 0;    // its (first) screen's rotation: 0, 90, 180 or 270
    // Its (first) screen's size in the game's own pixels, before the
    // rotation: 0 where MAME doesn't say (a vector screen).
    int     width = 0;
    int     height = 0;
    // That screen's refresh rate in Hz, as -listxml gives it ("59.185606"),
    // and how many screens the machine has: with its lines, what a video
    // mode of the game's own is made from. 0 where MAME doesn't say;
    // FinalBurn Neo's list gives a size and no rate.
    double  refresh = 0;
    int     screens = 0;
    // Its picture's shape on the glass, its width over its height, where
    // FinalBurn Neo's list says (libretro::readDat()); 0 for MAME's own,
    // which games.json doesn't keep.
    double  aspect = 0;
    // The set its files go on in, its parent or its BIOS ("neogeo"), as
    // FinalBurn Neo's list says; none of MAME's own, nor kept, as aspect.
    QString romOf;
    // Its difficulty's DIP switch, where the board has one (the first such).
    Dip     difficulty;
    bool    bios = false;  // a BIOS set (neogeo), which other games start from
    bool    device = false;
    bool    runnable = true;

    // A game to list: not a BIOS or a device, and MAME can run it.
    bool isGame() const { return !bios && !device && runnable; }
    QVariantMap toVariant() const;
    static Machine fromVariant(const QString &name, const QVariantMap &map);
};

// Reads -listxml as it comes, a chunk at a time.
class ListXmlReader {
public:
    // Ready for another run's output.
    void reset();
    void addData(const QByteArray &chunk);
    // The machines read whole since the last call.
    QList<Machine> take();
    // MAME's build, as its root element has it: "0.276 (unknown)".
    QString build() const { return m_build; }
    // Not XML MAME wrote (a premature end is no error: more may come).
    bool failed() const;

private:
    void read();

    QXmlStreamReader m_xml;
    QList<Machine>   m_done;
    Machine          m_machine;
    bool             m_inMachine = false;
    int              m_depth = 0;      // within the machine element
    bool             m_hadDisplay = false;
    // Within the machine's difficulty DIP switch, its settings read.
    bool             m_inDifficulty = false;
    // A text element of the machine's being read (description, year,
    // manufacturer) and its text so far: it may come over several chunks.
    QString          m_field;
    QString          m_text;
    QString          m_build;
};

// A game's cfg file (MAME's own, cfg/<set>.cfg, which it reads as the game
// starts and writes as it ends) with a DIP switch set to value: its port in
// the game's input, as MAME writes one (tag, DIPSWITCH, mask, its default
// and the value), in place of any it had of that switch; the rest of the
// file as it was. A new file for none, or one MAME can't read. The file as
// it is, to the byte, where it sets the switch so already: its one port
// with the value, or no port of it (and no file) for the board's own
// setting, as MAME writes none for a switch at its default.
QByteArray withDip(const QByteArray &cfg, const QString &system, const Dip &dip, int value);

// The inputs a cfg file of MAME's own binds (the ports MAME writes for what
// was set in its menu's Input settings, a <newseq> each): they come before
// the controller file's, so before the players' Game Buttons. A DIP switch's
// port, which has no <newseq>, isn't one.
QStringList boundPorts(const QByteArray &cfg);

// What MAME is told of the screen (Settings → Arcade → Emulator Video): its
// shape ("4:3", "16:9"), where its pixels aren't square (720×240 for JAMMA
// 240p is a 4:3 tube, which MAME would take as 3:1 and squeeze the picture
// on; "" leaves them square); and with integer, that a game's lines are
// drawn whole, once or twice, the width to the picture's shape, where at
// least one of each fits in the screen's (screenLines): a game with more is
// spread over them, as MAME would otherwise draw it once and cut it. fill
// (Game Picture on Fit to Screen): the picture stretched over the whole
// screen, whatever its shape, and none of the rest. monitor: Settings →
// Screen → Rotation, a monitor turned on its side ("Turned Right", "Turned
// Left"), against which the picture is turned to stand upright on it (-rol,
// -ror): a vertical game's lines then lie along the screen's, a horizontal
// game's width across them.
QStringList screenArguments(const Machine &machine, int screenLines, const QString &shape, bool integer,
                            bool fill = false, const QString &monitor = QString());
// The screen's shape a game's picture is drawn to (screenArguments()'s
// shape, and every other engine's), from Emulator Video → Screen Shape
// (setting: "4:3", "16:9", "Square Pixels", or "" for Auto) on a screen of
// that many pixels, a tube's or not (DisplayOutput::isTube()): "" for the
// screen's pixels taken as square. Auto is 4:3 on a tube and square pixels
// elsewhere. 4:3 on a screen of HD's 16:9 frame that isn't a tube (HDMI's
// 1280x720 and 1920x1080) is the frame's own: HDMI sends such a frame as
// 16:9 to any set, which shows it so (a set of the old shape between bars),
// and a picture drawn for 4:3 over it would come out a third too wide.
QString screenShapeFor(const QString &setting, bool tube, const QSize &screen);
// MAME's -video for Emulator Video → MAME Video (setting: "OpenGL", "BGFX",
// "Accelerated", "Software"; "" for Auto, MAME's own). MAME built for SDL
// (Linux, macOS) names its accelerated and software renderers accel and soft;
// MAME for Windows (windows) names them d3d and gdi, and takes any other name
// as gdi.
QString videoOption(const QString &setting, bool windows);
// A monitor turned on its side, as Settings → Screen → Rotation, Vertical
// Games and a game's own options name it; isTurned(): whether a value is
// either (else Horizontal, or a game's Default).
inline constexpr QLatin1String kTurnedRight("Turned Right");
inline constexpr QLatin1String kTurnedLeft("Turned Left");
inline bool isTurned(const QString &monitor) {
    return monitor == kTurnedRight || monitor == kTurnedLeft;
}

// A set's file or folder name MAME may know: letters, digits and underscores
// only. Anything else (a space, a wildcard MAME would match against every
// machine it has) can't be one, and MAME isn't asked about it.
bool isShortName(const QString &name);

// A file as it is now, to tell when it has changed: its size and when it was
// last written; "" for none. What a file read is kept against, by the Arcade
// module (games.json's, romcheck.json's) and by High Scores (scores.json's).
QString stampOf(const QFileInfo &file);

// The maker a game is listed under: "Namco (Midway license)" → "Namco",
// "Capcom / Mitchell" → "Capcom"; a company under its own name whichever of
// its arms, mergers and legal forms made the game: "Nintendo of America" →
// "Nintendo", "SNK Playmore" → "SNK", "Taito America Corporation" → "Taito".
// "" for none.
QString makerOf(const QString &manufacturer);
// Its decade: "1981", "198?" and "1981?" → "1980s"; "" when the year doesn't
// say ("19??").
QString decadeOf(const QString &year);
// A game's title, its description without what tells its versions apart:
// "Galaga (Namco rev. B)" → "Galaga", "Truxton / Tatsujin" → "Truxton".
QString titleOf(const QString &description);
// Whether a machine is a bootleg or a hack of a game rather than its maker's
// own release, as MAME names them: its description says so in parentheses
// ("Galaga (bootleg)", "Pac-Man (Midway, speedup hack)", "Puckman (Japan
// set 1, Probably Bootleg)"), or its maker does ("bootleg", "bootleg
// (Playmark)", "hack").
bool isBootlegOrHack(const Machine &machine);
// A region arcade sets' names give, as Settings → Arcade → Regions lists it.
struct Region {
    QString     id;      // as the setting keeps it: "usa"
    QString     name;    // as Settings shows it: "USA"
    QStringList words;   // as the names write it: "USA", "US"
};
// Every region a set's name may give, in Regions' order: World, USA,
// Europe, Asia, Japan, Korea, China, Hong Kong, Taiwan, Hispanic, Brazil,
// Oceania, and Others for those the list doesn't name (Israel, Middle East).
// A country with few sets of its own counts as its region: Germany, Italy or
// UK as Europe, Canada as USA, Australia as Oceania.
const QList<Region> &regions();
// The ids of the regions a set's name gives in its parentheses, as MAME and
// FinalBurn Neo write them, in regions()' order: "(USA 910206)" → usa,
// "(910522 World)" → world, "(Japan / World)" → world, japan, "(Israel, Ver.
// 100)" → others; none for a name without one ("Galaga (Namco rev. B)"). A
// title's words don't count (Street Fighter II: The World Warrior).
QStringList regionsOf(const QString &description);
// The board or system a driver is for, as the Arcade screen names it, from
// its source file: "capcom/cps1.cpp" → "CPS-1", "neogeo/neogeo.cpp" →
// "Neo-Geo"; any other, the driver's own name: "nintendo/dkong.cpp" →
// "DKONG". "" for none.
QString systemOf(const QString &sourceFile);

// The genre arcade players know a game by, from its catver.ini category
// (progettosnaps' list), without the "* Mature *" mark and a TTL game's
// "TTL *": "Fighter / Versus" is Fighting, "Fighter / 2.5D" Beat 'em Up
// (Final Fight), "Shooter / Flying Vertical" Shmup, "Platform / Shooter
// Scrolling" Run and Gun (Metal Slug), "Shooter / Gun" Light Gun, "Driving /
// …" Racing; any other is its main category: Platform, Sports, Puzzle, Maze,
// Climbing, Shooter…
QString genreOf(const QString &category);

// The genres of catver.ini: each set's, genreOf() its category:
// "sf2=Fighter / Versus" → "sf2" → "Fighting". Empty for a file that can't
// be read.
QHash<QString, QString> readGenres(const QString &path);

// How the credits bought on the Arcade screen go in, in MAME
// (coinScript()) and in FinalBurn Neo (libretro::coinDown()) alike: from
// kCoinDelayMs into the game, past the start-up checks most boards run
// (Galaga's RAM and ROM test, the Neo-Geo BIOS's); each coin held
// kCoinHoldMs and let go kCoinGapMs, as a coin mech's switch would be:
// games read it once a frame, and some count a coin only once it has been
// there a few frames.
inline constexpr int kCoinDelayMs = 5000;
inline constexpr int kCoinHoldMs = 100;
inline constexpr int kCoinGapMs = 200;
// The Lua MAME runs as the game starts (-autoboot_script) to put the credits
// bought on the Arcade screen in: player 1's coin pressed that many times,
// timed by the game's own clock, so a game MAME warns about first waits for
// it.
QString coinScript(int coins);
// Settings → Arcade → Show Stats in MAME (statsScript()): a line drawn on
// MAME's UI container every frame, in the top left corner of the screen a
// twentieth in from its edges, made again once a second: the game's frames
// over the last second (its first screen's) and MAME's speed; with system, the processor's load
// (all cores, from /proc/stat over that second), the first thermal zone's
// temperature and UNDERVOLT or THROTTLED as a Raspberry Pi's firmware
// reports them now (its get_throttled node, soc/soc:firmware's on a Pi 4,
// the one under the soc's address on a Pi 5), each left out where its file
// can't be read. Run again at a reset, it adds nothing.
QString statsScript(bool system);
// The one script MAME is given (-autoboot_script, which takes one): Show
// Stats' line, then the credits; "" for neither, and then no script.
QString autobootScript(int coins, bool stats, bool system);

// The controller file MAME is started with (-ctrlr): each player's controller
// (Settings → Controls) as MAME's joystick of that number, by MAME's name for
// it (mapdevice, padDevices(); a name a second player shares, two pads of one
// model, is left to MAME's order, which OSD/OS gives MAME's SDL on Linux:
// controllers::playerJoystickDevices()), and Coin and Start together on any
// player's, or Esc, to
// leave the game, MAME's own way out, so it saves what it keeps on the way.
// arcade: each player's Arcade Buttons as MAME names its joystick's inputs
// (controllers::ArcadeBinds::mame: Button 1 to 8, Coin and Start; "" for
// none), empty for a player who has none: that player's buttons, coin and
// start are those, beside MAME's keys for them, and Coin and Start the way
// out.
QString controllerConfig(const QStringList &playerDevices, const QList<QStringList> &arcade = {});

// A pad in one of XInput's four slots on Windows, as XInput says it.
struct XInputSlot {
    int slot = -1;
    quint16 vendor = 0;
    quint16 product = 0;
    int subtype = 0;   // XINPUT_DEVSUBTYPE_*: 3 and 0x13 an arcade stick's and pad's
};
// The pads in XInput's slots now; none elsewhere than on Windows, or where
// XInput says no vendor and product (XInputGetCapabilitiesEx).
QList<XInputSlot> xinputSlots();

// How MAME has each player's pad: the device="…" of its mapdevice line, ""
// for a player without one, and how its buttons are numbered there.
struct PadDevice {
    QString id;
    // MAME's name for it can't be told (on Windows, a pad XInput has no slot
    // of, or SDL knows by its name alone): the line is SDL's GUID, which
    // matches nothing there, and the pad goes where MAME's order puts it.
    bool byOrder = false;
    // An arcade stick in an XInput slot: MAME numbers its triggers before
    // its shoulder buttons (xinputArcadeInputs()).
    bool xinputArcade = false;
    // DirectInput's: MAME numbers its buttons as the pad does, which
    // OSD/OS doesn't know, so its Game Buttons are MAME's own.
    bool ownButtons = false;
};
// Each player's pad (SDL's GUID, "" for none) as MAME names it. On Windows
// (MAME's winhybrid, xinput: xinputSlots()): "XInput Player <n>" for one in an
// XInput slot, found by its vendor and product (two of a model take their
// slots in order), else DirectInput's product id. Elsewhere (MAME's sdlgame,
// which names a pad by SDL's GUID): its vendor, product and version, which
// every SDL gives it alike, where no other player's pad has them too, else
// the whole GUID.
QList<PadDevice> padDevices(const QStringList &playerGuids, bool windows, const QList<XInputSlot> &xinput = {});
// A player's inputs (controllers::ArcadeBinds::mame) as MAME's XInput numbers
// an arcade stick's buttons: its triggers Button 5 and 6, its shoulder
// buttons 7 and 8, its sticks' 9 and 10.
QStringList xinputArcadeInputs(const QStringList &inputs);

// What a game that couldn't start lacked, from MAME's output: the files it
// couldn't find, and the sets it looked for them in (its own, its parent's,
// a BIOS's).
struct Missing {
    QStringList files;
    QStringList sets;
};
Missing missingFiles(const QString &output);

// The line MAME printed that says what went wrong ("Fatal error: …"): the
// last of its last few lines that says error, else its last line, never one
// of ALSA's (the library's complaints about a missing sound card).
QString lastError(const QString &output);

} // namespace mame
