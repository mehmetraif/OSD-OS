#pragma once
#include <QDateTime>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QThreadPool>
#include <QUrl>
#include <QVariant>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>
#include "ArcadePictures.h"
#include "LanFiles.h"
#include "Libretro.h"
#include "Mame.h"
#include "OwnMode.h"
#include "Recomp.h"
#include "RecompNet.h"
#include "RomCheck.h"

class AppCore;
class ArcadeDb;
namespace background {
class Pace;
}
class DisplayHandoff;
class FbneoInstaller;
class LanRooms;
class PadHold;
class ProgramInstaller;
struct ProcessEnd;
class RetroAchievements;
class RetroAchievementsAccount;
class QNetworkAccessManager;
class QNetworkReply;
class QUdpSocket;
class ScriptLauncher;
class GameSystem;
class QTimer;

// The Arcade module: the arcade games in its folder, played in MAME (the
// standalone emulator, a program of its own: Debian's mame package on the
// OSD/OS image), or in RetroArch with the FinalBurn Neo core (libretro::),
// for a game it has, where RetroAchievements and online play are.
//
// - The games are the folder's sets: a zip, a 7z or a folder each, named
//   after the game's short name, BIOS sets beside them. MAME says what each
//   is (-listxml, asked only about sets it hasn't been asked about, kept in
//   <data>/arcade/games.json until MAME itself changes, read as the list
//   first opens), and BIOS sets and devices aren't listed. The folder,
//   games.json, catver.ini and the pictures are read off the GUI thread
//   (read()): a full set is tens of thousands of files.
// - Two screens list them, Settings → Arcade → Screen's. The original, the
//   tree (requestEntries), lists them under Recently Played, Favorites,
//   Search, All Games, and by players, decade and maker, and those neither
//   MAME nor FinalBurn Neo plays, or MAME can't open by their names, under
//   Not Recognized. The
//   Arcade screen lists them a filter at a time (filters(), filterGames()):
//   All Games, Favorites, Recently Played, RetroAchievements (the games it
//   has achievements or leaderboards of), Playable Online (those that can be
//   played online), Vertical Games (those whose screen stood upright,
//   madeSets()), each genre
//   (made from catver.ini's categories, in the games folder or in
//   <data>/arcade), each number of players, each decade and each publisher,
//   and Not Recognized, as
//   Settings → Arcade → Menu Filters chooses; gameDetails() says what a game
//   is: its system, maker, year, players, picture (the games folder's snap
//   folder, or MAME's own snapshots) and how long it has been played
//   (<data>/arcade/playtime.json).
// - A game plays as a takeover through a ScriptLauncher of the module's own
//   ("arcade" to DisplayHandoff), MAME's keeping in <data>/arcade: its
//   settings, NVRAM, high scores (the hiscore plugin, High Scores), save
//   states and the like, and the controller file Settings → Controls'
//   players are given to it in (mame::controllerConfig). The credits bought
//   on the screen go in as it starts (mame::coinScript). It ends the way
//   MAME does, Coin and Start together on any player's controller or Esc,
//   never stopped from here: MAME ignores SIGTERM, and a game killed loses
//   what it would have saved.
// - Settings → Arcade → Play at Startup is the app's startup favourite
//   (app.startup_favorite, which a game's options set too) while it is one
//   of this module's games: the two are kept the same.
class ArcadeBackend : public QObject, private ArcadePictures::Catalog {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // The folder is being read, or MAME asked about sets it hasn't been
    // asked about yet.
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    // The folder is being read (refresh()): what is in it is known once it
    // is false again, which a startup favourite waits for.
    Q_PROPERTY(bool reading READ reading NOTIFY readingChanged)
    // The list the games are shown from: the Arcade screen's filter or the
    // tree's open folder, as the views say it. In a list named after an
    // engine (engineLists(): TAD reComp's, each recomp engine's) Auto is
    // that engine for every game it plays, whatever Auto is elsewhere
    // (engineOf()): its details, its options, hosting and play go by it.
    // "" for any other list.
    Q_PROPERTY(QString openList READ openList WRITE setOpenList NOTIFY openListChanged)
    // The engine whose list the main menu opened (its row's: get_menu_entries()),
    // "" for none: listed while the module is open, whatever Menu Filters
    // says of it. Set as the module opens, before its screen lists anything.
    Q_PROPERTY(QString menuList READ menuList WRITE setMenuList NOTIFY menuListChanged)
    // What stands in the way of the list, for a help line: a folder that
    // can't be read, no MAME. "" when nothing does.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    // The games folder is there to be read (and copied into).
    Q_PROPERTY(bool folderReadable READ folderReadable NOTIFY problemChanged)
    // A game has been played this run: on the original screen, the first
    // waits longer before MAME takes the screen, for how to come back to be
    // read.
    Q_PROPERTY(bool played READ played NOTIFY playedChanged)
    // A recomp engine's game waiting on a copy of its set that its programs
    // can read (recomp::makeCopy(), the first time a .7z set is played in
    // SF3comp): the loading screen's line meanwhile; "" otherwise.
    Q_PROPERTY(QString preparing READ preparing NOTIFY preparingChanged)
    // The RetroAchievements account RetroArch plays FinalBurn Neo's games under
    // (Online High Scores): RetroAchievementsAccount's user(), state() and
    // message().
    Q_PROPERTY(QString achievementsUser READ achievementsUser NOTIFY achievementsChanged)
    Q_PROPERTY(QString achievementsState READ achievementsState NOTIFY achievementsChanged)
    Q_PROPERTY(QString achievementsMessage READ achievementsMessage NOTIFY achievementsChanged)
    // A Web API key is kept, for the leaderboards, the pictures and the
    // achievements; RetroAchievementsAccount::keyRefused() and keyWorks().
    Q_PROPERTY(bool achievementsKey READ achievementsKey NOTIFY achievementsChanged)
    Q_PROPERTY(bool achievementsKeyRefused READ achievementsKeyRefused NOTIFY achievementsChanged)
    Q_PROPERTY(bool achievementsKeyWorks READ achievementsKeyWorks NOTIFY achievementsChanged)
    // Settings → Arcade → FinalBurn Neo's download (downloadFbneo()): under
    // way, how far (0 to 100), and why the last one failed ("" when it
    // didn't).
    Q_PROPERTY(bool fbneoDownloading READ fbneoDownloading NOTIFY fbneoChanged)
    Q_PROPERTY(int fbneoProgress READ fbneoProgress NOTIFY fbneoProgressChanged)
    Q_PROPERTY(QString fbneoMessage READ fbneoMessage NOTIFY fbneoChanged)
    // The same page's download of RetroArch itself (downloadRetroArch(), on
    // Windows): the same three.
    Q_PROPERTY(bool retroarchDownloading READ retroarchDownloading NOTIFY fbneoChanged)
    Q_PROPERTY(int retroarchProgress READ retroarchProgress NOTIFY fbneoProgressChanged)
    Q_PROPERTY(QString retroarchMessage READ retroarchMessage NOTIFY fbneoChanged)
    // Settings → Arcade → MAME's download of MAME (downloadMame(), on
    // Windows), the same three again.
    Q_PROPERTY(bool mameDownloading READ mameDownloading NOTIFY mameChanged)
    Q_PROPERTY(int mameProgress READ mameProgress NOTIFY mameProgressChanged)
    Q_PROPERTY(QString mameMessage READ mameMessage NOTIFY mameChanged)
    // The look through every game for pictures (downloadPictures(), Read
    // the Games Again): { active (under way, or waiting to go on), source
    // ("RetroAchievements" or "progetto-SNAPS", the pass it is on), done and
    // total (the games looked at of this pass's), asked (games asked about
    // so far), failed (games whose pictures couldn't be had), again (waiting
    // to try those again), result (how the last look ended, "" for none
    // yet) }.
    Q_PROPERTY(QVariantMap picturesProgress READ picturesProgress NOTIFY picturesProgressChanged)
    // Check ROMs (checkRoms()): { active (under way), stage ("Archives":
    // their tables read, FinalBurn Neo's side; "MAME": its -verifyroms),
    // done and total (the stage's sets), held (waiting for the folder to be
    // read and MAME to answer for its sets, or for a game or MAME's download
    // to end), result ("" for none yet, "Done", or why it stopped) }.
    Q_PROPERTY(QVariantMap romCheckProgress READ romCheckProgress NOTIFY romCheckChanged)
    // The status icons the module adds (AppCore's statusIcons): "hiscore"
    // while Save High Scores is on, "trophy" while Online High Scores plays
    // with RetroAchievements and its account is signed in (or signs in at
    // the next game), "globe" while Online Play is on, "network" while LAN
    // Play is.
    Q_PROPERTY(QStringList statusIcons READ statusIcons NOTIFY statusIconsChanged)
public:
    explicit ArcadeBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                           DisplayHandoff *handoff, QObject *parent = nullptr);
    ~ArcadeBackend() override;

    // Who has the screen (DisplayHandoff) while a game plays: the menus let
    // go of the pads for it (main.cpp).
    static constexpr const char *kHandoffOwner = "arcade";

    // The screen the games play on, as OSD/OS has it: a TV's tube or not
    // (DisplayOutput::isTube()), and its size in pixels. Emulator Video's
    // Auto goes by it: on a tube MAME and RetroArch are told it is 4:3,
    // whatever its pixels are, and draw a game's lines whole where they fit
    // (mame::screenArguments(), libretro::viewportAspect()). Its refresh in
    // Hz (0 where not known): on a Raspberry Pi's console a screen too big
    // or too slow for a game has it ask for 1920x1080 at 60 Hz
    // (libretro::gameMode(), gameMode()).
    void setScreen(bool tube, const QSize &size, double refresh = 0);
    // Where the display connectors' modes are read (<dir>/cardN-<name>/modes,
    // /sys/class/drm), or a test's folder.
    void setDrmFolder(const QString &dir) { m_drmFolder = dir; }
    // The ranges of the monitor the display output in force is for, as its
    // preset names them (DisplayOutput::monitor(): Switchres's line for a
    // 15 kHz arcade monitor on the JAMMA presets and a PC's 15 kHz outputs;
    // "" for an output that names none, HDMI and composite among them, and
    // off the OSD/OS image).
    // Emulator Video → Game's Own Mode makes each game's mode within them,
    // and is offered only where there are some (ownModeUnavailable()).
    void setMonitor(const QString &range) { m_monitor = range; }
    // A video, a game, a browser or a script has the screen (main.cpp), or
    // no longer does: what the module downloads and unpacks by itself (the
    // engines an update raises: gigabytes on the card the video may be read
    // from) waits meanwhile, and for kScreenFreeMs after.
    void setScreenTaken(bool taken);
    // (a test's moment after)
    void setScreenFreeDelay(int ms);
    // osdos_keepmode.so, which an emulator started on a game's own mode is
    // preloaded with so that it keeps it: beside the app; a test's.
    void setKeepModeLibrary(const QString &path) { m_keepModeLibrary = path; }
    // Why Game's Own Mode can do nothing on this machine, "" where it can:
    // a Raspberry Pi or a PC drawing on the console, on a display output
    // that names its monitor's ranges, with osdos_keepmode.so there.
    QString ownModeUnavailable() const;

    // Where the games are: the module's Games Folder, else Games/Arcade in
    // the media folder, beside Local Files' Movies (on the image, the card's
    // OSD-OS partition).
    Q_INVOKABLE QString gamesFolder() const { return m_gamesFolder; }
    // Looks in the folder again (each time the list opens), off the GUI
    // thread, and then asks MAME about any set it hasn't been asked about.
    Q_INVOKABLE void refresh();

    // The original screen's tree: a folder of it ("top" its top), or
    // undefined while MAME is being asked: entriesReady(path) follows (then
    // "top" holds only Recently Played and Favorites, and entriesReady("top")
    // follows too). A game is { name, path ("game:" and its set), isFolder,
    // game (its set), detail (its year, maker, players, how well MAME runs it
    // and its file, a line each) }; a set under Not Recognized is { name (its
    // file's), path ("unknown:" and the set), kind: "unknown", detail (why,
    // two lines) }. A folder of games is a RowList, its rows made as they are
    // read, any other an array. Every folder asked for gets
    // entriesReady again once what it holds may have changed: MAME has
    // answered.
    Q_INVOKABLE QVariant requestEntries(const QString &path);

    // The Arcade screen's filters, in the order ◄ ► goes round them:
    // [{ id, name, count }]. id: "all" (All Games, with a game in the
    // folder), "favorites" and "recent" (Favorites and Recently Played, with
    // or without a game on them: the screen says so, filterStatus()), "lan"
    // (LAN Games, with LAN Play on, even while no one on the local network
    // hosts a game), "online" (Online Games, with Online Play on, even
    // while no one in the lobby hosts a game of the folder's), "lobby"
    // (RetroArch Lobby: every room of it, with Online Play on, even while it
    // has none), "achievements", "netplay" and "vertical" (RetroAchievements,
    // Playable Online and Vertical Games, with a game on them), "genres/<genre>",
    // "players/<n>", "years/<decade>" ("years/unknown"),
    // "makers/<publisher>", "unknown" (Not Recognized), and last "search"
    // (Search: its own row, then the games setSearch()'s words find); all
    // but All Games, the filters of rooms and Search only while Menu Filters
    // shows them, but Not Recognized in All Games' place when none of the
    // sets is a game. The lists and the filters of rooms come with a game in
    // the folder: with none the screen says why there are no games. While
    // MAME is being asked with no game known yet (listHeld()), only Favorites
    // and Recently Played with a game on them, and LAN Games and Online Games
    // while someone hosts one; the rest once it has answered. With games
    // known, a set new to the folder is on none of them until MAME has
    // answered for it: gamesChanged() follows, a batch of them at a time.
    Q_INVOKABLE QVariantList filters();
    // A page of a filter: its games from first on, count at most, as
    // { set, name (its title), favorite }; Online Games' and LAN Games' with
    // the room too, { room (its id), host, lan (LAN Games'), detail (LAN
    // Games': lanRooms()'s), info (what is said of the room, for the Arcade
    // screen's box: rooms()'s or lanRooms()'s) }; RetroArch Lobby's as
    // { set ("" for a game not in the folder), name (its title and host),
    // favorite, room, host, lobby
    // (the room as lobby() has it) }; Search's first row as { set: "",
    // search: true, name (the words, or "Search" for none) }; Not
    // Recognized's as { set, name (its file's), unknown: true }.
    Q_INVOKABLE QVariantList filterGames(const QString &filter, int first, int count);
    // Where a set is in a filter: -1 when it isn't in it. On Online Games,
    // LAN Games and RetroArch Lobby, where a game is once for each room that
    // hosts it, room's row (a room's id), else the game's first.
    Q_INVOKABLE int filterIndex(const QString &filter, const QString &set, int room = -1);
    // What Search looks for, as it is typed (the Arcade screen's search,
    // live): how many rows Search has now, its own and the games found,
    // which filters() and filterGames() then give. Every game while nothing
    // is typed.
    Q_INVOKABLE int setSearch(const QString &words);
    Q_INVOKABLE QString search() const { return m_search; }
    // A filter not in filters() that may be in a moment: RetroAchievements
    // while its list of games is still to be read, a recomp engine's while
    // its sets are checked (gamesChanged() follows).
    Q_INVOKABLE bool filterPending(const QString &filter) const;
    // What the screen says of a set: { set, name (its description, MAME's or
    // FinalBurn Neo's), system, maker, year, players, playTime (seconds
    // played), pictures (file URLs, ArcadePictures::picturesOf()), picture (the
    // first, "" for none), vertical, engine (engineOf()) }; for one under Not
    // Recognized { set, name (its file's), unknown: true, detail (why, and what
    // to do, a line each) }; {} for a set not in the folder.
    Q_INVOKABLE QVariantMap gameDetails(const QString &set);
    // A set's pictures downloaded as the game is shown (the Arcade screen, Game
    // Details), as Settings → Arcade → Game Pictures → Source allows: those
    // RetroAchievements has of its game, or its parent's, with a Web API key
    // kept, into the snap folder (once, unless they have been, are being,
    // RetroAchievements has none this run, a try failed less than ten minutes
    // ago or the folder can't be written); then, for a game still without any
    // picture, progetto-SNAPS' through ArcadeDB (ArcadePictures::wantSnaps()).
    // picturesChanged() as each is in.
    Q_INVOKABLE void wantPictures(const QString &set);
    // What Settings → Arcade → Game Pictures shows: { games (the folder's),
    // withPictures (those with a picture of any kind), achievements and
    // snaps (whether Game Pictures' Source has each source on), key ("none",
    // "refused", "works" or "given": the Web API key's state), writable (the
    // snap folder can be written in), snapFolder, titlesFolder }.
    Q_INVOKABLE QVariantMap picturesInfo() const;
    QVariantMap picturesProgress() const;
    // manifest: download_pictures (action), and the Game Pictures page's
    // Download Pictures: every game's pictures looked for, from the sources
    // Game Pictures' Source allows (ArcadePictures::startPictureSweep()); one under way
    // starts anew.
    Q_INVOKABLE void downloadPictures();
    // Settings → Arcade → Check ROMs: whether every game's files are whole,
    // for MAME (its -verifyroms) and FinalBurn Neo (the CRCs of its list
    // against the archives' tables). Started here alone, never by itself:
    // it reads every archive of the folder. What it found holds for a game
    // while its archive, its parent's and its BIOS set's are unchanged, and
    // MAME and FinalBurn Neo's list are the same: an engine missing files
    // isn't chosen where the other has them all (engineOf()), the game says
    // so in its details, and Hide Incomplete Games leaves out those whole in
    // neither. One under way goes on; MAME's part waits while a game plays.
    // Asked for before the folder has been read, or while MAME is still
    // asked about its sets, it starts once both are done, held until then.
    Q_INVOKABLE void checkRoms();
    // What the Check ROMs page shows: { checked (when, "" for never), games
    // (those it checks), complete, fbneoOnly (whole for FinalBurn Neo, not
    // MAME), mameOnly (the other way), incomplete (whole in neither engine
    // that knows it), unchecked }.
    Q_INVOKABLE QVariantMap romCheckInfo() const;
    QVariantMap romCheckProgress() const;
    // A game's achievements on RetroAchievements, for its Game Details
    // (Details.qml), as RetroAchievements::achievements() reads them with
    // the Web API key and the account's user: { state, achievements,
    // progress }, state "nokey" without a key and "refused" with one
    // RetroAchievements refused. gameAchievementsReady() once read.
    Q_INVOKABLE QVariantMap gameAchievements(const QString &set);
    // Of those, the Arcade screen's box's count, without the list: { state,
    // earned, total, progress }.
    Q_INVOKABLE QVariantMap achievementCount(const QString &set);
    // An achievement's badge (RetroAchievements' picture of it, by its name),
    // in colour once earned or grey till then, as a file URL; "" until it has
    // been downloaded, as it is first shown: badgesReady() then. Kept beside
    // the games' pictures, in the snap folder, as achieve_<set>_<id>.png
    // (achieve_<set>_<id>_lock.png the grey one), which no game's pictures
    // are taken for; in <data>/arcade/badges where the snap folder can't be
    // written.
    Q_INVOKABLE QString achievementBadge(const QString &set, int id, const QString &name, bool earned);

    // Starts a game in its engine (engineOf()), which has the screen until it
    // ends: finished(). credits: the coins MAME puts in as it starts (9 at
    // most; FinalBurn Neo takes them from the coin button; a recomp engine's
    // games none, their coins going in in the game). False, with
    // lastError(), when it couldn't be started; nothing was.
    Q_INVOKABLE bool play(const QString &name, int credits = 0);
    // How a game in that engine is left, for the screens that say it
    // ("mame", "fbneo", a recomp project's id): "together", Coin and Start
    // pressed together at once (MAME's and RetroArch's own); "hold", held
    // for two seconds, a tap opening the game's own menu (a recomp engine's
    // on Linux, where OSD/OS reads the pads beside it: PadHold; on a pad with
    // no Back, its Start alone for five); "menu",
    // from the game's menu's Quit, which the two open (a recomp engine's
    // elsewhere); "quit", held for two seconds, or Esc, its programs'
    // own, with no menu (a recomp engine's whose row says "menu": false,
    // TAD reComp Programs').
    Q_INVOKABLE QString wayBack(const QString &engine) const;
    // The game playing ended as its own way back ends it (SIGTERM, which its
    // SDL turns into a quit, so it saves what it keeps on the way): a
    // remote's Back held on the Play screen, which no game reads.
    Q_INVOKABLE void leaveGame();
    // Player 1's Select / OK as Settings → Controls has it: the inputs of
    // player 1's pad that do it (InputManager's controllerPage() row,
    // input.cfg's tokens), told as a game is started (Root.qml's
    // startGame()), as InputManager alone knows them. A recomp engine's
    // in-game menu then confirms with the same face button
    // (recomp::menuEnvironment()).
    Q_INVOKABLE void setMenuSelect(const QStringList &inputs) { m_menuSelect = inputs; }
    // The hold's watch, for a test's stand-in pad.
    PadHold *padHold() const { return m_padHold; }
    // The engine a game plays in: a recomp project's id ("cps2recomp", CPS-2
    // Recomp) for a set it plays (recompPlays(): installed, one of its sets,
    // its check passed), the one chosen in its options, else the first in
    // the projects' order that plays it (Auto: recompFor()) and can stand
    // its picture up on the monitor as it is turned (recompTurn(); one that
    // can't is passed over while MAME or FinalBurn Neo can play it), unless
    // MAME or FinalBurn Neo was chosen; "fbneo", RetroArch with the
    // FinalBurn Neo core, for a set FinalBurn Neo has, chosen in its options,
    // or by itself (Auto) while Online High Scores, Online Play or LAN Play
    // is on, which only it has, or with no MAME, and always for one MAME
    // doesn't know (fbneoOnly()); else "mame".
    // In an engine's own list (openList), that engine on Auto.
    QString engineOf(const QString &set) const;
    QString openList() const { return m_openList; }
    QString menuList() const { return m_menuList; }
    void setMenuList(const QString &engine);
    void setOpenList(const QString &list);
    // A game's choices of engine, for its options: [{ id ("auto", "mame",
    // "fbneo", a recomp project's id), label, current }], Auto naming the one
    // it picks. Only Auto and MAME for a set FinalBurn Neo hasn't, or without
    // it; only Auto and FinalBurn Neo for one MAME doesn't know: with nothing
    // to choose between, the game's options have no Engine. Each recomp
    // engine for a set it plays, after them, in the projects' order.
    Q_INVOKABLE QVariantList engineChoices(const QString &set) const;
    Q_INVOKABLE void setEngine(const QString &set, const QString &engine);
    // A game's difficulty, for its options, where MAME plays it and its board
    // sets it with a DIP switch (mame::Machine's difficulty): [{ id, label,
    // current }], the switch's settings in MAME's order, the one chosen (or
    // the board's own) current; none otherwise. setDifficulty() keeps the
    // game's (Settings' difficulties, by set), which play() writes into MAME's
    // cfg file for it before it starts.
    Q_INVOKABLE QVariantList difficultyChoices(const QString &set) const;
    Q_INVOKABLE void setDifficulty(const QString &set, const QString &name);
    // A vertical game's monitor, for its options, while Settings → Screen →
    // Monitor isn't turned: [{ id, label, current }], "default" (Emulator
    // Video → Vertical Games', named: "Default (Horizontal)"), "Turned
    // Right" and "Turned Left"; none otherwise. setMonitor() keeps the
    // game's (Settings' monitors, by set), which it is played and hosted
    // with (monitorFor()).
    Q_INVOKABLE QVariantList monitorChoices(const QString &set) const;
    Q_INVOKABLE void setMonitor(const QString &set, const QString &monitor);

    // Settings → Arcade → Favorites (Favorites.qml): the favourites as a
    // file of their own, osdos-favorites.txt in the games folder (on an
    // OSD/OS card, its OSD-OS partition, which a computer opens), a game's
    // set a line, its title after a # (favoritesText()); and back from it,
    // the games it names added to the favourites as far as they hold
    // (kMostFavorites). Each answers { ok, message }, the message a line on
    // how it went, the file named.
    Q_INVOKABLE QString favoritesFile() const;
    Q_INVOKABLE int favoritesCount() const;
    Q_INVOKABLE QVariantMap exportFavorites();
    Q_INVOKABLE QVariantMap importFavorites();
    // The favourites' sets, in the list's order.
    QStringList favoriteSets() const;
    // The sets added to the favourites, those not there yet, as many as
    // fit: { added, there, full, saved } (full: those that didn't fit;
    // saved: false where the list couldn't be written, and none was added).
    QVariantMap addFavorites(const QStringList &sets);
    // The file's text of the sets, a title after each; and the sets a file
    // names (anything after a # left out, a line's set alone, MAME's names
    // and TAD reComp mods' alone: isFavoriteName()).
    QString favoritesText(const QStringList &sets) const;
    static QStringList setsOfFavoritesText(const QString &text);
    // A name a favorites file or OSD/OS Setup may give: MAME's, or a TAD
    // reComp mod's (libretro::tadModOf()) of [a-z0-9_.+-], no path.
    static bool isFavoriteName(const QString &set);
    // RetroArch, the FinalBurn Neo core and its list of games are there.
    bool fbneoReady() const;
    // RetroArch and TAD reComp's core (libretro::tadCorePath()) are there.
    bool tadReady() const;
    // The recomp engines (recomp::Project, modules/arcade/
    // recomp-projects.json, read as the backend is made), in the file's
    // order, which is Auto's among them.
    QList<recomp::Project> recompProjects() const;
    // The recomp project an engine's id names; nullptr for none (MAME,
    // FinalBurn Neo, an engine no longer there).
    const recomp::Project *recompProject(const QString &engine) const;
    // A recomp engine plays the set: it is installed, the set is one of its
    // games' (its own or another region's, its sets file), and the set's
    // files passed its check (recomp::checkSet(), recompVerdict()), and the
    // version installed has a program for the game (one downloaded before an
    // update raised the version may lack the games the new one brings).
    bool recompPlays(const QString &engine, const QString &set) const;
    // The first recomp engine, in the projects' order, that plays the set;
    // "" for none.
    QString recompFor(const QString &set) const;
    // What an engine's check said of a set: nullptr for a set it doesn't
    // know, one not checked yet, or with it not installed.
    const recomp::Verdict *recompVerdict(const QString &engine, const QString &set) const;
    // An engine here that knows the set hasn't said yet whether it plays it:
    // its check of the folder is still to come or under way (recompChanged()
    // as it ends), which a startup favourite waits for. Not for a game MAME
    // or FinalBurn Neo was chosen for.
    Q_INVOKABLE bool recompAwaited(const QString &set) const;
    // The list of the sets an engine plays, read once (its sets file beside
    // recomp-projects.json, or an empty one where the app has none).
    const recomp::Catalog &recompCatalog(const QString &engine) const;
    // Its check of the folder's sets it knows: under way, as its page says.
    bool recompChecking(const QString &engine) const;
    // A look at the games folder's names is under way (refresh()).
    bool looking() const { return m_looking; }
    // What was read no longer holds for a reason the folders' names wouldn't
    // show: the next refresh() reads the folder in full rather than looking
    // at its names. After a game (it may have left a snapshot), and Read the
    // Games Again.
    void markChanged();
    // FinalBurn Neo can play the game: it is ready, has the set, and the set
    // is a zip or a 7z named as it looks for it (not a folder of files, not
    // in capitals).
    bool fbneoPlays(const QString &set) const;

    // Online Play (Settings → Arcade → Online Play): the netplay lobby's
    // rooms (lobby.libretro.com) of the folder's games FinalBurn Neo plays,
    // newest first: [{ id, set, title, host, country, password (it asks for
    // one, typed as it is joined), engine ("fbneo"), tag ("RA"), info (the
    // room as lobby() has it, matched against ours, for the Arcade screen's
    // box) }]; then each recomp engine's matches (recompnet::Match) its own
    // service's lobby lists, in the projects' order, of the games of the
    // folder that pass its check (recompPlays()) at the version installed
    // here, with engine (its id), tag (its project's), watch (a match under
    // way, which is watched rather than joined) and info (recompRoomInfo()),
    // their ids kRecompRoomBase and up, kept while the match is listed.
    // refreshRooms() reads the lobby again, once at a time, and each
    // installed recomp engine's lobby with it (recompnet::lobbyUrl(): its
    // service asked for the matches of the protocol its pinned release
    // speaks, nothing sent but that): roomsChanged(), and the Online Games
    // folder and filter listed again, once it has. It reads our own
    // RetroArch's and core's versions too, once for each
    // (readOwnVersions()), roomsChanged() once each has been read. Turned
    // off, Online Play forgets the lobbies and stops the reads under way.
    QVariantList rooms() const;
    Q_INVOKABLE void refreshRooms();
    // A recomp room's ids are these and up, apart from RetroArch's lobby's
    // (its own count from 1) and LAN Games' (LanRooms').
    static constexpr int kRecompRoomBase = 1 << 30;
    // A recomp engine's room, for its page (Lobby.qml): Online Games' of that
    // id, or LAN Games' (lan), as its row's info has it; {} for one no longer
    // listed.
    Q_INVOKABLE QVariantMap recompRoom(int id, bool lan) const;
    // Where an engine's lobby is read, and a code looked up: its project's
    // service, or a stand-in's (a test's, or OSDOS_<pins>_ONLINE_URL's).
    void setRecompService(const QString &engine, const QUrl &url);
    // Online Games' last row, Join by Code, after every room (filterRooms(),
    // filters() and the tree's roomEntries(), not rooms()): a recomp
    // engine's match out of its lobby (one hosted with Host Password, or
    // with --host alone), joined by the code its host's game shows. There
    // with Online Play on while an engine installed here asks its service
    // which game a code is (recompnet::joinsByCode()): codeEngines(), their
    // names in the projects' order. Its row is { set "", name, room
    // (kJoinByCodeRoom, kept as the rooms come and go), joinCode true, info
    // { kind "code", engines } }.
    static constexpr int kJoinByCodeRoom = kRecompRoomBase - 1;
    Q_INVOKABLE QStringList codeEngines() const;
    // A code typed there looked up (recompnet::typedCode(): in capitals, its
    // dashes and spaces left out): GET <service>/v1/code/<CODE> of each of
    // those engines' services, asked as its lobby is (no name, no account,
    // no cookie; an answer of a megabyte at most), with Online Play on
    // alone. Returned at once: { state "looking", code } while they are
    // asked; else { state "error", title, message }: Online Play off, no
    // engine installed that joins by code, or not a code. codeLookedUp()
    // then says what they answered: { state "found", code, matches: [{
    // engine, core (its project's name), title, set, version, players }] },
    // a match for each engine whose service knows the code and whose match
    // can be joined from here (the protocol and the version installed here,
    // a game of the folder whose set passed the engine's check); else {
    // state "error", code, title, message }: no match with the code, one of
    // another version (both said), of a game not in the folder (named), one
    // its service won't let join (full, under way: its own words), or no
    // service reached. One at a time: another, or cancelCodeLookup(), drops
    // the one under way, whose answers then go nowhere; Online Play turned
    // off drops it too.
    Q_INVOKABLE QVariantMap lookUpCode(const QString &typed);
    Q_INVOKABLE void cancelCodeLookup();
    // A match the last lookup found, joined in its engine's program as a
    // listed match is (joinRoom(): its --join with the code, the name Online
    // Name has and the people at this machine): finished() when it ends;
    // false, with lastError(), for an engine or a code the lookup didn't
    // find, Online Play off, or a game that couldn't be started.
    Q_INVOKABLE bool joinCode(const QString &engine, const QString &code);
    // The engine a game is played in over the network (lan: on the local
    // network), for the Play screen and the game's options: the recomp
    // engine it plays in (engineOf()) where that project plays so
    // (recompnet::playsOnline(), playsOnLan()), else "fbneo" (RetroArch).
    Q_INVOKABLE QString netEngine(const QString &set, bool lan) const;
    // What Host Password does for a game: { taken (a password hosts it:
    // RetroArch's, or a recomp engine's match out of its lobby,
    // recomp::Project::onlineUnlisted), note (what the row says of it: how
    // a recomp engine hosts with one, or that it can't take one) }.
    Q_INVOKABLE QVariantMap hostPassword(const QString &set) const;
    // The whole lobby as last read, every core's rooms, for the RetroArch
    // Lobby page: { state ("loading" until it has been read, "ready", or
    // "failed"), problem (why it couldn't be read), rooms }. Each room is
    // { id, title (the folder's name for a game it has, else as its host
    // wrote it), rom, set ("" for none), crc, core, coreVersion, subsystem,
    // retroarch, frontend, host, country, relay ("" for a room reached
    // straight), players, spectators, minutes (since it was hosted; -1 for
    // these where the lobby doesn't say), password, spectatePassword,
    // connectable, joinable (from here: one of rooms()), why (it isn't, ""
    // for one that is), coreMatch and retroarchMatch (its core's version and
    // its RetroArch's against ours: "same", "other", or "unknown" where
    // either isn't known; coreMatch "" for another core's room) },
    // FinalBurn Neo's first, then by core and title; and ours, yourCore and
    // yourRetroArch ("" where not known), with yourCoreState and
    // yourRetroArchState: "read", "reading" (still), "failed" (it couldn't
    // be), or "missing" (not installed here).
    Q_INVOKABLE QVariantMap lobby() const;
    // A room joined, or a game hosted through the relay Settings chose, in
    // RetroArch with FinalBurn Neo, as play() starts a game: finished() when
    // it ends; false, with lastError(), when it couldn't be started. With a
    // password (libretro::Launch::password, "" for none): the room's, as
    // typed, or the one the game is hosted with. It goes to RetroArch in the
    // game's config alone, kept nowhere else, and is never logged; one it
    // can't take (libretro::passwordProblem()) starts nothing.
    // A recomp engine's room (kRecompRoomBase and up) is joined in its
    // program by its code (recompnet::Way::Join), or watched there, under
    // way, where the project lets viewers in (Watch); a game that plays in a
    // recomp engine (netEngine()) is hosted in its program, through its
    // service and in its lobby (Host), with the name Online Name has
    // (recompName()); with a password, out of the lobby, joined by the code
    // its game shows (Unlisted), the password itself going nowhere, or not at
    // all where the project has no such way (hostPassword()).
    Q_INVOKABLE bool joinRoom(int id, const QString &password = QString());
    Q_INVOKABLE bool hostGame(const QString &set, const QString &password = QString());
    // Whether a game can be hosted: Online Play on, FinalBurn Neo there, the
    // set its, a zip or a 7z, not found incomplete by Check ROMs, and this
    // machine's memory enough for RetroArch's states of it (setMemory(),
    // netplayRefusal()); a game of a recomp engine's, that engine playing
    // online (netEngine()).
    Q_INVOKABLE bool canHost(const QString &set) const;
    // The lobby's address: lobby.libretro.com's, or a stand-in's (a test's,
    // or OSDOS_LOBBY_URL's).
    void setLobbyUrl(const QUrl &url) { m_lobbyUrl = url; }
    // This machine's memory in bytes (SystemInfo::memoryTotal(); -1 where it
    // isn't known). A game is hosted, or a room of it joined, online or on
    // the local network only where it has the memory RetroArch's states of
    // it need on the core it plays on (libretro::netplayMemory()): Akai
    // Katana's online, 10 GB to join and 18.8 GB to host, and on the local
    // network, on OSD/OS's own core, 2 and 3.1 GB. Playable Online, Online
    // Games and LAN Games leave out the others, the lobby says why of a room
    // of one, and starting one says why.
    void setMemory(qint64 bytes);
    // The Raspberry Pi this is (board::family()), which Emulator Video's
    // Frame Buffers and MAME Vsync and Sound Buffer go by on Auto; a test's.
    void setBoard(board::Family family) { m_board = family; }
    // The system's time zone, as Settings → System has it
    // (systemlocale::timeZone(), else Qt's), which Relay Server goes by while
    // it has nothing saved; a test's ("" for none).
    void setTimeZone(const QString &zone) { m_timeZone = zone; }
    // Settings → Arcade → Relay Server as it is in force: the one saved, else
    // the nearest to the system's time zone (libretro::relayForTimeZone()), by
    // the row's name ("Madrid"), for the row to show while nothing is saved.
    Q_INVOKABLE QString relayServer() const;
    // manifest: relay_server's choices (dynamicOptionsReady): the five
    // relays by the row's names, saved as they are named, the one nearest
    // the time zone marked default: true, so that the row shows it while
    // nothing is saved, without saving it.
    Q_INVOKABLE void relayServerOptions();

    // LAN Play (Settings → Arcade → LAN Play): the games RetroArch hosts on
    // the local network, found by a query broadcast there that each host
    // answers (libretro::readLanAnswer()), of the folder's games FinalBurn
    // Neo plays: [{ id, set, title, host, detail, password, engine, tag,
    // info (what the host answered with, as lobby() has a room, matched
    // against ours, with address, the host's on this network, and file, the
    // game's in the folder: the Arcade screen's box) }], an
    // id kept while the host answers with the same game, and a room kept
    // through one query it isn't heard in; and the recomp engines' games
    // another OSD/OS hosts there and announces (recompnet::Announcement), of
    // the folder's games that pass the engine's check, with watch and info
    // as rooms() has them (a game under way is watched, where the project
    // lets viewers in, and isn't listed where it doesn't). One in an engine
    // that isn't installed here, or in another version, is listed too, of a
    // set in the folder that the engine knows: with the engine to download
    // first (get, below) where that has the host's version, else not to be
    // joined, its info saying what it needs (joinable, why, engineHere).
    // refreshLanRooms() asks again, once
    // at a time, and listens a second: lanRoomsChanged(), and the LAN Games
    // folder and filter listed again (entriesReady(), gamesChanged()) once
    // the rooms, their lines or why there are none are other than they were.
    // Our versions are read for them as for the lobby's, and the rooms' lines
    // said again once they are. LAN Play turned off forgets the rooms.
    // A game hosted there that isn't in the folder, whose files its host's
    // OSD/OS sends (LanFiles.h, Share Games on LAN there), is listed too, of
    // no set (""), with get: true, its info's get what there is to download
    // ({ size, files: their names, engine, engineSize: the engine's name and
    // about how large it is, where that is to download too }), and nothing to
    // join until it is (getLanGame()). Each such host is asked for them as
    // its room is heard.
    QVariantList lanRooms() const;
    Q_INVOKABLE void refreshLanRooms();
    // Such a game made ready to play here: the engine it plays in installed
    // as Settings → Arcade does, where it isn't here (lanEngineFor()), then
    // its files downloaded from its host into the games folder, the folder
    // read again and the game checked as any other new in it is. lanGame(),
    // how that stands, as { state, title, host, size, files, needs,
    // needsSize, error, again }, the state "offered" (nothing asked for yet:
    // needs, the engine's name, where one is to be installed), "engine"
    // (that being installed: waits says what for, where it hasn't begun),
    // "getting" (the files, lanGameProgress()), "reading" (being checked),
    // "failed" (error says why; again: it can be asked for again, a download
    // cut short going on from where it was), "gone" (not hosted any more) or
    // "ready": to be joined, its room then also { set, watch, password,
    // engine (a recomp engine's id) }. One at a time: another asked for, or
    // stopLanGame(), gives up on it (an engine being installed is installed
    // all the same). False, with lastError(), where it can't be begun.
    Q_INVOKABLE QVariantMap lanGame(int room) const;
    Q_INVOKABLE bool getLanGame(int room);
    Q_INVOKABLE void stopLanGame();
    // { received, total }, in bytes, or in hundredths while its engine is
    // installed; lanGameProgressChanged() as they come, a few times a second.
    Q_INVOKABLE QVariantMap lanGameProgress() const;
    // The port the game hosted here is sent from, 0 while none is: a test's.
    quint16 lanFilesPort() const;
    // What LAN Games says while it lists no game, as { name, detail }:
    // FinalBurn Neo not installed, the network still being asked, why it
    // couldn't be, or that no one there hosts a game of the folder's.
    QVariantMap lanStatus() const;
    // What a filter says in its list's place while it has no game, as
    // { name, detail } (the detail for the help line; {} for a filter that
    // says nothing): LAN Games as lanStatus(); Online Games that FinalBurn
    // Neo isn't installed, the lobby is still being read, why it couldn't
    // be, or that no one there hosts a game of the folder's; Favorites and
    // Recently Played that nothing is on them yet, and how a game comes to
    // be.
    Q_INVOKABLE QVariantMap filterStatus(const QString &filter) const;
    // A room joined straight at its host, or a game hosted on the local
    // network alone (libretro::Launch::Netplay::LanHost), as play() starts a
    // game, with a password as joinRoom() and hostGame() take one. A recomp
    // engine's room is joined, or watched, at its host's address and port
    // in its program, without its service (recompnet::Way::LanJoin,
    // LanWatch); a recomp engine's game hosted at its project's port without
    // the service (LanHost), and announced on the local network while it
    // runs (LanRooms::startAnnouncing()), as under way once its program says
    // its match is on (recompnet::matchUnderWay()): no password there.
    Q_INVOKABLE bool joinLanRoom(int id, const QString &password = QString());
    Q_INVOKABLE bool hostLanGame(const QString &set, const QString &password = QString());
    // canHost() for LAN Play; a CV1000 game only where OSD/OS's LAN core is
    // (playsOnLanCore()).
    Q_INVOKABLE bool canHostLan(const QString &set) const;
    // LanRooms' announcement of the recomp game hosted here, for tests.
    bool announcingLan() const;
    // The one line of advice Host LAN Game gives on this machine for set, or
    // "" for none (libretro::hostAdvice()): read as it is shown, as LAN Sync
    // and the network may have changed. None for a game hosted in a recomp
    // engine, whose programs know nothing of LAN Sync. setOverWifi() for a
    // test's network.
    Q_INVOKABLE QString hostAdvice(const QString &set = QString()) const;
    void setOverWifi(std::optional<bool> overWifi) { m_overWifi = overWifi; }
    // The controller types set plays with online hosted from here, "panel"
    // (FinalBurn Neo's 6-Button Panel on every port, with an arcade panel's
    // players among this machine's, in a game of up to four players) or
    // "classic" (RetroArch's own): libretro::hostLayout(). A game joined is
    // "classic" until its host says, which comes with the ports, after the
    // Play screen. On the local network (lan), hosted or joined, "panel" for a
    // game of up to four players, as an OSD/OS host has it whatever its
    // players.
    Q_INVOKABLE QString onlineLayout(const QString &set, bool hosting, bool lan = false) const;
    // LanRooms::setDiscovery(), setListenTime() and setClaimPort().
    void setLanDiscovery(const QString &address, quint16 port);
    void setLanListenTime(int ms);
    void setLanClaimPort(quint16 port);
    // What says a core's name and version (libretro::readCoreInfo()), the
    // core's path given last: a copy of the app run with --core-info, or a
    // test's stand-in.
    void setCoreInfoCommand(const QStringList &command) { m_coreInfoCommand = command; }
    // How long our RetroArch, or that copy of the app, is given to say its
    // version: 10 s, or a test's.
    void setVersionReadTimeout(int ms) { m_versionReadMs = ms; }
    // RetroAchievements' Web API and media server: its own, or a stand-in's.
    void setAchievementsServers(const QUrl &api, const QUrl &media);
    // ArcadeDB's scraper service, progetto-SNAPS' pictures' way here: its
    // own, or a stand-in's.
    void setPictureServer(const QUrl &arcadeDb);
    // ArcadePictures::setSweepInterval() and setRetryInterval().
    void setPictureSweepInterval(int ms);
    void setPictureRetryInterval(int ms);
    // Whether that look is under way.
    bool sweepingPictures() const;

    // Account page (Settings → Arcade → RetroAchievements Account):
    // RetroAchievementsAccount::signIn() and signOut().
    Q_INVOKABLE void signInAchievements(const QString &user, const QString &password);
    Q_INVOKABLE void signOutAchievements();
    // The account's Web API key (RetroAchievements' settings page), for
    // reading leaderboards, pictures and achievements; "" forgets it. A key
    // is asked about at once: achievementsKeyWorks or achievementsKeyRefused.
    Q_INVOKABLE void setAchievementsKey(const QString &key);
    // The kept key asked about, while neither is known (the page opens).
    Q_INVOKABLE void checkAchievementsKey();
    // RetroAchievementsAccount::setSignInCore() and setSetupRetryInterval().
    void setSignInCore(const QString &path);
    void setSetupRetryInterval(int ms);
    // Where catver.ini is downloaded from when neither folder has one
    // (downloadGenres()): progettosnaps' own, OSDOS_GENRES_URL's (none when
    // it is empty), or a stand-in's.
    void setGenresUrl(const QUrl &url) { m_genresUrl = url; }
    // How long before it is tried again with no network; a test's.
    void setGenresRetry(int ms) { m_genresAgainMs = ms; }
    // The Arcade screen's high scores for a game that plays in FinalBurn Neo
    // while Online High Scores is on and a key is kept: its RetroAchievements
    // leaderboard (RetroAchievements::board()), { state, title, entries };
    // { state: "off" } for any other game, whose are the High Scores
    // module's. leaderboardReady() once one asked for has been read.
    Q_INVOKABLE QVariantMap leaderboard(const QString &set);

    // FinalBurn Neo's page (Settings → Arcade → FinalBurn Neo): { retroarch
    // (its program, "" for none), core ("" for none), coreDate (its file's,
    // yyyy-MM-dd), downloaded (the core is the one downloadFbneo() put
    // there), packaged (it is the one OSD/OS's package brought, built from
    // scripts/engines.env's commit), hasPackaged (the package brought one,
    // played or not), latest (libretro's newest, chosen over the package's
    // with downloadFbneo()), version (the package's commit, short, and its
    // date: "2b0c1c0 (261021)"), games (how many its list has), license (its
    // file, "" for none), canDownload (libretro builds it for this machine,
    // and this build can unpack it), canDownloadRetroarch (libretro builds RetroArch
    // itself for this machine: 64-bit Windows), retroarchDownloadVersion
    // (the one downloadRetroArch() fetches, the OSD/OS image's),
    // retroarchDownloaded (the RetroArch found is the one it put there) }.
    Q_INVOKABLE QVariantMap fbneoInfo() const;
    // The licence's text (fbneoInfo().license), "" for none.
    Q_INVOKABLE QString fbneoLicenseText() const;
    // Downloads the core, its list of games and its licence (FbneoInstaller);
    // fbneoProgressChanged() as it goes, fbneoChanged() as it starts and
    // ends, and the list read again once it is in. Over a package's core it
    // is libretro's newest, chosen over it (libretro::latestChosen()).
    // Nothing while a game plays (running()); a FinalBurn Neo game is
    // refused while it goes on, as while RetroArch's does.
    Q_INVOKABLE void downloadFbneo();
    // Where downloadFbneo() takes the core's zip from: libretro's build
    // server; or a stand-in's (a test's).
    void setFbneoCoreArchive(const QUrl &url) { m_fbneoCoreArchive = url; }
    // Back to the package's core: the newest one downloaded is deleted with
    // its list and licence, and the games read again.
    Q_INVOKABLE void useOwnFbneo();
    // Downloads RetroArch itself, libretro's build for Windows, into
    // <data>/arcade/retroarch (ProgramInstaller), over one downloaded
    // before; the same signals, and the list read again once it is in, as
    // FinalBurn Neo's games play now. Nothing while a game plays.
    Q_INVOKABLE void downloadRetroArch();
    // MAME's page (Settings → Arcade → MAME): { mame (its program, "" for
    // none), downloaded (it is the one downloadMame() put there),
    // canDownload (mamedev builds it for this machine: 64-bit Windows),
    // downloadVersion (the one downloadMame() fetches, the OSD/OS image's),
    // plugins (its hiscore plugin is beside it), pluginsFolder (where) }.
    Q_INVOKABLE QVariantMap mameInfo() const;
    // Downloads MAME for Windows, the version the OSD/OS image has, into
    // <data>/arcade/mame (ProgramInstaller), over one downloaded before;
    // mameProgressChanged() as it goes, mameChanged() as it starts and
    // ends, and the games read again once it is in.
    Q_INVOKABLE void downloadMame();
    // Where downloadMame() takes MAME's archive from: mamedev's release, on
    // a machine it is built for; or a stand-in's (a test's), on any, where
    // the MAME there is then one it downloaded (raiseOwnDownloads()), with
    // the SHA-256 it is checked against (none: the release's).
    void setMameArchive(const QUrl &url, const QString &sha256 = QString()) {
        m_mameArchive = url;
        m_mameArchiveSha256 = sha256;
    }

    // Settings → Arcade → a recomp engine's page (Recomp.qml, opened with
    // its project's id), by its id: { name (its project's, "CPS-2 Recomp"),
    // about, license and size (its page's words), repo (its GitHub
    // repository), offered (its project has a release for this system and
    // engines.env a SHA-256 for its archive, or OSD/OS's package brings its
    // programs; and the app has its list of sets: recompOffered()), why
    // (it isn't: the BSDs without the package's programs, another
    // processor, a release without this system's archive), packaged (its
    // programs are the package's own build, recomp::packagedFolder():
    // nothing to download or remove), installed (its programs are in
    // <data>/arcade/<its id>, or the package's), on (recompWanted()), onMenu
    // (its row on the main menu: get_menu_entries()), ask (what is asked
    // before it is turned on where that downloads it: { question, about,
    // verb }, none where it is installed), folder, version (the one
    // installed, as its SOURCE.txt says; "" where it doesn't), pinned (the
    // one downloadRecomp() fetches, engines.env's), canDownload (offered,
    // not the package's, and this build unpacks its archive: minizip and
    // zlib), archive (its file's name), games (the folder's sets it plays,
    // their check passed), failed (those of its sets whose check didn't),
    // checking (the check under way), downloading, progress (0-100),
    // message (why its download or removal failed, "" for none), removing };
    // none for an id no project has. recompChanged() and
    // recompProgressChanged() say it has changed.
    Q_INVOKABLE QVariantMap recompInfo(const QString &engine) const;
    // Turns a recomp engine on or off ("recomp_on.<its id>"), as its row
    // and its page in Settings → Arcade do: on, it is downloaded where it
    // isn't here (downloadRecomp()), and in use once it is; off, nothing of
    // it is offered (no list, no game of Auto's, no rooms) while its programs
    // stay, and one still downloading is stopped.
    Q_INVOKABLE void setRecompOn(const QString &engine, bool on);
    // Its list's row on the main menu ("recomp_menu.<its id>", off until it
    // is turned on), there while the engine is on and installed.
    Q_INVOKABLE void setRecompOnMenu(const QString &engine, bool shown);
    // AppCore's main menu rows: those engines' lists, { name, params: {
    // engineList: <its id> } }, which Root.qml opens the games on.
    Q_INVOKABLE QVariantList get_menu_entries();
    // manifest: the recomp engines' rows (dynamicOptionsReady, each under
    // its key, "recomp_on.<its id>", as one choice): { id ("on", "off"), on,
    // label (On, Off, Waiting, a download's "45%", Failed, Removing), note
    // (why, for the help line), ask (recompInfo()'s) }. Sent again as they
    // change, once a page has asked.
    Q_INVOKABLE void recompRows();
    // Downloads a recomp engine's release for this system, the version
    // engines.env pins, checked against its SHA-256, into <data>/arcade/
    // <its id> (ProgramInstaller::recomp()), over one downloaded before,
    // whose user folder and portable.txt stay: as its page asks, as it is
    // turned on (setRecompOn()), and by itself after an update
    // (raiseRecomps()). recompProgressChanged() as it goes, recompChanged()
    // as it starts and ends, and the games read again once it is in: the
    // engine is in use at once. Not beside a game of its own, nor where the
    // package brings its programs.
    Q_INVOKABLE void downloadRecomp(const QString &engine);
    // Its folder taken away whole, its programs, settings and saves (off
    // the app's thread, recompChanged() as it starts and ends), and the
    // games read again: nothing of the engine is offered after, the other
    // engines' as they were, and it is off. Not beside a game of its own, nor its download,
    // nor the package's programs.
    Q_INVOKABLE void removeRecomp(const QString &engine);
    // Its programs are there: the package's own (recomp::packagedFolder(),
    // a program there for a game of its list), else a download's
    // (recomp::launcherPath()), looked for with the others: programs().
    bool recompInstalled(const QString &engine) const;
    // Turned on in Settings → Arcade, whether it is here yet or not: as
    // saved ("recomp_on.<its id>"), else where it is installed.
    bool recompWanted(const QString &engine) const;
    // In use: installed, and on. What offers its games, its list and its
    // rooms goes by this.
    bool recompOn(const QString &engine) const;
    // The system the recomp engines' releases are chosen for: this
    // machine's, or a test's (recomp::systemOf()'s os and arch).
    void setRecompSystem(const QString &os, const QString &arch);
    // Where downloadRecomp() takes an engine's archive from and the SHA-256
    // it is checked against: its project's release; or a stand-in's (a
    // test's).
    void setRecompArchive(const QString &engine, const QUrl &url, const QString &sha256);
    // How soon an engine's raise that failed is tried again (raiseRecomps(),
    // raiseOwnDownloads()): a minute, or a test's.
    void setRaiseRetry(int ms) { m_raiseRetryMs = m_raiseRetryFirstMs = ms; }
    // What the screens call an engine: "MAME", "FinalBurn Neo", a recomp
    // project's name ("CPS-2 Recomp"); "" for none.
    Q_INVOKABLE QString engineName(const QString &engine) const;
    Q_INVOKABLE QString lastError() const { return m_lastError; }
    // What MAME printed in the last game's run.
    Q_INVOKABLE QString output() const;

    // The link a LAN game goes over: Settings → Network's Wi-Fi and
    // Bluetooth (WifiManager and BluetoothManager, read by their
    // properties: Wi-Fi's state and current, Bluetooth's inputConnected),
    // given once by main.cpp; none, as in a test that gives none, warns of
    // nothing.
    void setLinkSources(QObject *wifi, QObject *bluetooth);
    // The one line Host LAN Game (room -1) and a LAN Games room (its id)
    // show of the link to the local network, or "": "Wi-Fi is on 2.4 GHz
    // with Bluetooth pads: use 5 GHz or a cable" when the route to the room's
    // host (hosting: to the local network) goes through the Wi-Fi device on
    // a frequency below 3000 MHz while a Bluetooth input device is connected
    // (linkadvice::warning()). The route is the kernel's (/proc/net/route,
    // OSDOS_PROC_NET_DIR standing in for /proc/net); elsewhere than on Linux
    // there is none, and nothing is said. Written to the log when it changes.
    Q_INVOKABLE QString lanLinkWarning(int room = -1) const;

    // manifest: rescan (action): MAME asked about every set again; then
    // every game's pictures looked for (ArcadePictures::startPictureSweep()).
    Q_INVOKABLE void rescan();
    // manifest: start_filter's choices (dynamicOptionsReady): All Games,
    // with Online Play on RetroArch Lobby, and Favorites, Recently Played and
    // the genres, players, decades and publishers there are, those Menu
    // Filters shows.
    Q_INVOKABLE void startFilterOptions();
    // manifest: menu_filters' (dynamicOptionsReady): under a heading each,
    // the lists, the genres, players, decades and publishers there are, as
    // { id (the filter's), label, default }; a heading as { label,
    // heading: true }. A publisher's is off until turned on: a full set has
    // hundreds.
    Q_INVOKABLE void menuFilterOptions();
    // manifest: regions' (dynamicOptionsReady): every region a set's name
    // may give (mame::regions()), whatever the folder holds, as { id,
    // label }. Each is on until turned off.
    Q_INVOKABLE void regionOptions();
    // manifest: play_at_startup's: None and the favorites.
    Q_INVOKABLE void startupGameOptions();
    // manifest: online_name's value on its row (dynamicOptionsReady, its one
    // choice, as an account module's SIGN IN has it): the name in force,
    // nickname()'s, on the local network while LAN Play is on: the one
    // typed, else the default. The default isn't marked so: "(default)"
    // beside a device's name doesn't fit the row in Camcorder.
    Q_INVOKABLE void onlineNameOptions();
    // manifest: what this machine is, for the rows that do something only
    // on one (requires_capability's slot): dynamicOptionsReady's
    // "_capabilities", ["raspberry_pi"] on a Raspberry Pi (setBoard()), for
    // CPU at Full Speed and Emulator Video's Frame Buffers; [] elsewhere,
    // where the page dims them.
    Q_INVOKABLE void machineCapabilities();

    // The sets played last, newest first: the High Scores module's Recently
    // Played, as main.cpp hands them over.
    QStringList recentSets() const { return listedSets(QStringLiteral("recent")); }

    // MAME's program: DATA_ROOT/bin/mame, else mame on the PATH, else
    // Debian's /usr/games/mame (not on a service's PATH). "" for none.
    QString mamePath() const;
    // RetroArch's (libretro::programPath()).
    QString retroarchPath() const;

    bool    running() const override;
    // The folder being read; or a batch being asked, or more to ask once the
    // game playing has ended.
    bool    scanning() const override { return m_reading || m_scan != nullptr || !m_toAsk.isEmpty(); }
    // The games aren't listed yet: the folder is read for the first time, or
    // MAME asked with nothing known of any game there (the first time, Read
    // the Games Again, another MAME). Else the list stays through both, and
    // the sets asked about come into it as MAME answers.
    bool    listHeld() const { return scanning() && (m_held || !m_listed); }
    bool    reading() const override { return m_reading; }
    QString problem() const { return m_problem; }
    bool    folderReadable() const { return m_folderReadable; }
    bool    played() const { return m_played; }
    QString preparing() const { return m_preparing; }
    QString achievementsUser() const;
    QString achievementsState() const;
    QString achievementsMessage() const;
    bool    achievementsKey() const;
    bool    achievementsKeyRefused() const;
    bool    achievementsKeyWorks() const;
    bool    fbneoDownloading() const;
    int     fbneoProgress() const;
    QString fbneoMessage() const { return m_fbneoMessage; }
    bool    retroarchDownloading() const;
    int     retroarchProgress() const;
    QString retroarchMessage() const { return m_retroarchMessage; }
    bool    mameDownloading() const;
    int     mameProgress() const;
    QString mameMessage() const { return m_mameMessage; }
    QStringList statusIcons() const;

public slots:
    void onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);
    // OSD/OS Setup's account: <data>/arcade/retroachievements-setup.json,
    // owner-only, with the user, the password and the Web API key, written
    // by a card's osdos-setup as it starts, or by the app (src/util/
    // SetupFile) from a file beside it or pasted into Settings. Taken once
    // the event loop runs, and again at once for one pasted: the key kept,
    // and RetroArch signs in with the password as Settings' Sign In has it.
    // The file goes once RetroAchievements has answered, either way, or a
    // game has had the password, or Settings signs in or out in its place;
    // at once for the account signed in already, or with no RetroArch to
    // sign in with. While RetroAchievements can't be reached (the network
    // not up yet as OSD/OS starts), the sign-in is checked again a little
    // later, a few times, never beside a game, and the file stays for the
    // next start.
    void takeSetupAccount();

signals:
    void entriesReady(const QString &path);
    // What the filters hold may have changed: MAME has answered, the folder
    // isn't as it was, or Menu Filters has changed.
    void gamesChanged();
    void runningChanged();
    void preparingChanged();
    // A look at the games folder found it as it was last read (refresh()).
    void lookedAtNames();
    void scanningChanged();
    void readingChanged();
    void openListChanged();
    void menuListChanged();
    void problemChanged();
    void playedChanged();
    void achievementsChanged();
    void leaderboardReady(const QString &set);
    void gameAchievementsReady(const QString &set);
    void badgesReady();
    // ArcadePictures::picturesChanged().
    void picturesChanged(const QString &set);
    void picturesProgressChanged();
    void romCheckChanged();
    void statusIconsChanged();
    void roomsChanged();
    void lanRoomsChanged();
    // lanGame()'s state, and lanGameProgress()'s figures.
    void lanGameChanged();
    void lanGameProgressChanged();
    // What the services answered to a code (lookUpCode()).
    void codeLookedUp(const QVariantMap &result);
    void fbneoChanged();
    // The download's progress, apart: what the page reads of the rest
    // (fbneoInfo()) isn't read again with each step of it.
    void fbneoProgressChanged();
    // MAME's page the same way (mameInfo(), downloadMame()).
    void mameChanged();
    void mameProgressChanged();
    // The recomp engines' pages, any of them (recompInfo(),
    // downloadRecomp(), removeRecomp()).
    void recompChanged();
    void recompProgressChanged();
    // reason: "ok", "failed", "stopped" or "failed_to_start" (ScriptLauncher's);
    // notice: what to tell the player, else "": why it isn't "ok", and after
    // any end the Pi short of power or throttled during it (GameSystem).
    void finished(int exitCode, const QString &reason, const QString &notice);
    void dynamicOptionsReady(const QString &key, const QVariant &options);

private:
    // Where the emulators are and whether pictures can be saved, as last
    // looked for (programs(), kept for a second; forgetPrograms() has them
    // looked for anew).
    struct Programs {
        QString mame, retroarch, core, tadCore;
        // The recomp engines installed, by id: the download's launcher, or
        // the package's folder of programs; those of the package's.
        QHash<QString, QString> recomp;
        QSet<QString> recompPackaged;
        // Their versions, by id, as read (recompSourceVersion()): each
        // lobby's room asks, row by row, and each would read the file.
        QHash<QString, QString> recompVersions;
        // Those their programs go by online, read with them, "" where they
        // are the same (recompOnlineVersion()).
        QHash<QString, QString> recompOnlineVersions;
        // Whether a game's program is there, by its path, as asked
        // (recompHas()).
        mutable QHash<QString, bool> recompHas;
        QString snapFolder;
        bool snapWritable = false;
        QElapsedTimer looked;
    };
    mutable Programs m_programs;
    const Programs &programs() const;
    void forgetPrograms();
    void applySetting(const QString &key, const QVariant &value);
    void setGamesFolder(const QString &path);
    void setProblem(const QString &problem);
    // What makes the list's own problem: no folder, no MAME for a game that
    // needs it, MAME not answering. tellProblem(), with the folder and the
    // programs as last looked at.
    void checkProblem();
    void tellProblem();
    // No MAME, and a game of the list plays in nothing else (or there is
    // none). Not one a recomp engine that knows it is still checking, nor a
    // set only read beside another that one plays (its parent's).
    bool mameMissed() const;

    // What refresh() reads, by value: the read may finish after this object
    // is gone.
    struct Read {
        QString folder;                          // the games folder read
        QByteArray names;                        // namesOf() as it was read
        QHash<QString, QString> sets;            // as m_sets, m_misnamed and so on
        QSet<QString> misnamed;
        QSet<QString> folders;
        QHash<QString, QString> otherFolders;
        // Each archive's stamp by its set's name, its bios folder's too
        // (mame::stampOf()).
        QHash<QString, QString> stamps;
        // romcheck.json, read with games.json (cacheAsked).
        romcheck::Results roms;
        // games.json, when it was to be read (cacheAsked): what MAME said,
        // and the sets it had no machine of before it was asked about every
        // set again (one made by an older version: all it had none of).
        bool cacheAsked = false;
        QString identity;
        QString build;
        QHash<QString, mame::Machine> machines;
        // The same machines, a copy of their own for the saves to games.json
        // (m_savedMachines), made on the reading thread.
        QHash<QString, mame::Machine> savedMachines;
        QSet<QString> unknown;
        QSet<QString> unknownBefore;
        // catver.ini, when it wasn't the one read before (genresRead).
        bool genresRead = false;
        QString genresFrom;
        QHash<QString, QString> genres;
        // The pictures (ArcadePictures::read()).
        ArcadePictures::Found pictures;
        // FinalBurn Neo's list of games, when it wasn't the one read before
        // (fbneoRead).
        bool fbneoRead = false;
        QString fbneoFrom;
        QHash<QString, mame::Machine> fbneoMachines;
        QSet<QString> fbneoBios;
    };
    // Off the GUI thread: the games folder (made should it not be there),
    // games.json when withCache, catver.ini unless it is still genresFrom's,
    // FinalBurn Neo's list (dat) unless it is still datFrom's, and the
    // pictures.
    static Read read(const QString &folder, const QString &home, bool withCache, const QString &genresFrom,
                     const QString &dat, const QString &datFrom);
    void startRead();
    // What was read taken, the read begun again should the folder have
    // changed meanwhile; then, for refresh(), MAME asked about new sets.
    void onRead();
    // fn once the folder and games.json have been read: at once when they
    // have, for the settings' choices.
    void afterRead(std::function<void()> fn);
    void saveCache();
    QString looksForLowerCase(const QString &engine, const QString &set) const;
    // What MAME said of the sets, all forgotten: it is asked again. The sets
    // it had no machine of are kept apart until it has answered for them
    // (m_unknownBefore, mameLacks()).
    void forget();
    // MAME's program as it is: its path, size and time, which change with it.
    QString mameIdentity() const;
    void startScan();
    // Whether MAME may be started for the sets, asked about (-listxml) or
    // checked (Check ROMs' -verifyroms): not beside a game, one started or a
    // LAN game waiting for its ports (running()), nor beside MAME's
    // download, which puts its MAME in the folder it may run from. Each
    // goes on with them as it ends.
    bool mameMayRun() const;
    // The next batch asked about, once MAME may run (mameMayRun()).
    void scanNext();
    // The MAME asked about a batch stopped, for a game starting: the sets
    // it hadn't answered for are asked about first once the game has ended.
    void pauseScan();
    void takeMachines();
    void onScanFinished(const ProcessEnd &end);
    // Every set asked about: games.json saved, and the views told.
    void finishScan();
    // entriesReady for every folder asked for since the last time, and
    // gamesChanged().
    void emitShown();

    // A set under Not Recognized: a name that can't be a set's, one MAME has
    // no game of and FinalBurn Neo doesn't play either (fbneoOnly()), or one
    // MAME can't open by its name.
    bool isUnrecognized(const QString &set) const;
    // A set MAME is to be asked about: it could be one of its games, and
    // MAME has said nothing of it yet.
    bool unanswered(const QString &set) const;
    // A set MAME has no game of, as it last said: while it is asked about
    // every set again (Read the Games Again, another MAME), as it said before
    // until it has answered for the set.
    bool mameLacks(const QString &set) const;
    // A set MAME has no game of that FinalBurn Neo's list has, a zip or a 7z
    // named as it looks for: a game all the same, which always plays in it.
    bool fbneoOnly(const QString &set) const;
    // A set listed as a game: in the folder, a name MAME opens, and one of
    // its games (or one it wasn't asked about) or FinalBurn Neo's, not a BIOS
    // or a device; with Hide Hacks and Bootlegs on, not a bootleg or a hack
    // either (mame::isBootlegOrHack()); and not a set whose regions
    // (mame::regionsOf()) Regions has all turned off.
    bool isGame(const QString &set) const;
    // What MAME said of a set's machine; for a set it hasn't (it doesn't know
    // it, or there is none to ask), FinalBurn Neo's list's, should it have
    // the set; else none.
    const mame::Machine *machineOf(const QString &set) const;
    // The description of a set's machine (machineOf()), else the set's name;
    // what it is sorted by, and its title on the list.
    QString descriptionOf(const QString &set) const;
    QString sortKey(const QString &set) const;
    QString titleOf(const QString &set) const;

    // The folder's games (not BIOS sets, devices or sets under Not
    // Recognized, nor the sets Hide Hacks and Bootlegs and Regions leave
    // out) by name, the genres, players, decades and makers they are under,
    // and the sets under Not Recognized: made again only once the folder,
    // what MAME says of it or one of those settings has changed
    // (invalidate()), as a full set of MAME's games is tens of thousands.
    struct Index {
        QStringList games;
        QHash<QString, QMap<QString, QStringList>> places;   // kind → place → its games
        // kind → its places in the order they are listed, with what each is
        // called: players by number, decades with the years unknown last,
        // the rest by name.
        QHash<QString, QList<std::pair<QString, QString>>> sorted;
        QStringList unknown;
    };
    const Index &index() const;
    void invalidate() { m_indexed = false; m_madeSets.clear(); }
    // A game's place among the genres, players, decades or makers; "" for
    // none.
    QString placeOf(const QString &kind, const QString &set, const mame::Machine *machine) const;
    // The tree's folders of "players", "years" or "makers".
    QVariantList folders(const QString &kind) const;
    QVariant gameEntries(const QStringList &sets) const;
    QVariantMap gameEntry(const QString &set) const;
    QVariantMap unknownEntry(const QString &set) const;
    QVariantList listEntries(const QString &list) const;
    // The filters of the genres, players, decades and publishers that Menu
    // Filters shows: [{ id, name, count }].
    QVariantList placeFilters() const;
    // Whether Menu Filters shows a filter: as turned on or off there, else
    // on, but a publisher's.
    bool menuShows(const QString &filter) const;
    // A filter's sets, in the order it lists them.
    QStringList filterSets(const QString &filter) const;
    // A filter's rooms: Online Games' (rooms()), LAN Games' (lanRooms()) or
    // RetroArch Lobby's (lobby()'s); none for any other filter.
    QVariantList filterRooms(const QString &filter) const;
    // The games whose names (descriptionOf()) or sets have every one of the
    // words in them, as searchable() reads both: those whose name starts
    // with the words, or is the set, first; then those with a word starting
    // with the first; then the rest, each in the list's order. Every game for
    // no words.
    QStringList searchSets(const QString &words) const;
    // Each game's name and set as a search reads them, by its place in
    // index().games: made as a search first asks, and again once the index
    // has been.
    const QStringList &searchTexts() const;
    // Search's rows: its own (""), then searchSets(m_search); kept until the
    // words or the index change.
    const QStringList &searchRows() const;
    // A filter's made from what each game is now: RetroAchievements', the
    // games, by name, that achievements or a leaderboard's scores can be had
    // in, Playable Online's, those that can be played online, and Vertical
    // Games', those whose screen stood upright; an engine's list's
    // (engineLists()); kept until the filters may hold other games.
    QStringList madeSets(const QString &filter) const;
    // The engines' own lists among the filters and the tree's folders, by
    // id and name: TAD reComp's ("tadrecomp") while its core is ready, the
    // games it plays with its mods, then each recomp engine's installed,
    // the games it plays (TAD reComp Programs' with the mods of its games,
    // which play in the core).
    QList<std::pair<QString, QString>> engineLists() const;
    bool isEngineList(const QString &id) const;
    // Why a set is under Not Recognized, and what to do.
    QString unknownDetail(const QString &set) const;
    // ArcadePictures::Catalog: a set in the folder that isn't under Not
    // Recognized; a set, and the parent of a clone; the games listed; the
    // folder's sets.
    bool recognized(const QString &set) const override;
    QStringList setAndParent(const QString &set) const override;
    QStringList games() const override { return index().games; }
    QHash<QString, QString> sets() const override { return m_sets; }
    // The folder pictures are kept in: the games folder's snap folder, as it
    // is named there, else snap; "" while there is no games folder to read.
    // And the title screens' beside it, titles, as the picture packs for
    // MAME lay them out.
    QString snapFolder() const override;
    QString titlesFolder() const override;
    // Whether it can be written in (or, while there is none, the games
    // folder): not a read-only USB drive's.
    bool snapWritable() const override;
    // The Web API key's state: "none", "refused" or "given".
    QString achievementsKeyState() const override;
    // The sets on one of the module's lists (AppCore's), newest first.
    QStringList listedSets(const QString &list) const;
    // The file name MAME opens a set by: its short name in lower case.
    QString mameFileName(const QString &set) const;
    // The games folder's bios, samples or snap folder, as it is named
    // there; "" for none.
    QString otherFolder(const QString &name) const;
    QString rompath() const;
    QString pluginsPath() const;
    // The folder of a MAME with its own files beside it (an upstream build,
    // GroovyMAME): bgfx, plugins, hash, ini. "" for one installed as the
    // system's (Debian's), whose mame.ini says where they are.
    QString ownFolder() const;
    QString noticeFor(int exitCode, const QString &reason) const;
    QString fbneoNotice(int exitCode, const QString &reason, const libretro::Run &run) const;
    // A notice's last line after the game failed in `engine`: the others
    // that play it, to choose under Engine in its options, but one not
    // installed, one it doesn't work in and one Check ROMs found files
    // missing for; "" for none, or over the network, which its engine is
    // chosen for.
    QString otherEngines(const QString &engine) const;
    // Emulator Video → Screen Shape as it stands (mame::screenShapeFor()):
    // "4:3" or "16:9", Auto a tube's 4:3, 4:3 on HDMI's HD frame its own
    // 16:9; "" for square pixels, the screen's own. Integer Scale:
    // On, Off (unset too), Auto on a tube.
    QString screenShape() const;
    bool integerScale() const;
    // Whether this machine's games draw through KMS, on a Linux console
    // rather than a desktop; and whether MAME is given -waitvsync (MAME
    // Vsync: Auto on a Raspberry Pi 4 or 5 or a PC on the console).
    static bool onConsole();
    // The mode a game asks for on a Raspberry Pi's console (libretro::
    // gameMode(), by the connector the launcher found for the display preset,
    // OSDOS_DRM_DEVICE and OSDOS_DRM_CONNECTOR, else the first with a screen
    // plugged in), said in the log as it is asked for; nothing elsewhere.
    std::optional<libretro::GameMode> gameMode() const;
    QStringList connectorModes() const;
    bool mameVsync() const;
    // Emulator Video → Game's Own Mode: the video mode a game is started on
    // in that engine ("MAME", "FinalBurn Neo", a recomp project's name), made
    // from its lines and refresh rate within the monitor's ranges
    // (mame::ownModeFor()), figures' where given (a recomp engine's, its
    // program's own picture and rate), else ownModeFigures()'s, `across`
    // pixels across; none with the setting off, where it
    // can do nothing (ownModeUnavailable()), and for a game that gets none.
    // With the setting on, the log has one line for each game started: the
    // mode asked for and what it was made from, or why there is none.
    mame::OwnMode ownModeOf(const QString &set, const mame::Machine &figures, int across) const;
    std::optional<modetest::ModeLine> ownMode(const QString &set, const QString &engine,
                                              const std::optional<mame::Machine> &figures = std::nullopt,
                                              int across = mame::kOwnModeWidth) const;
    // A game started in a recomp engine (play() hands it here): its
    // program (recompProgram(), by the game's id) with its project's
    // ROM option (--rom) and the set's file, its options for what it keeps
    // (recomp::dataArguments(), their folders made first) and --fullscreen,
    // in its folder, the pads' environment and OSD/OS's SDL 3 on a console
    // (recompsdl::consoleEnvironment()),
    // through the module's ScriptLauncher as a takeover, as MAME is
    // (DisplayHandoff on a Pi's console), on the game's own mode where
    // Game's Own Mode gives one, the hold watched (PadHold) while it runs.
    // A set its programs can't read as it is (Verdict::copy) plays from its
    // copy (recomp::copyPath()), made first off the app's thread where it
    // isn't current: play() answers at once, the loading screen saying why
    // it waits (preparing), and the game starts once the copy is made, or
    // ends as failed_to_start, as a join waiting for its ports does.
    struct RecompEngine;
    // Over the network (net): how (recompnet::Way), the arguments its
    // program is given after --fullscreen for it (recompnet::arguments()),
    // and, hosted on the local network, what is announced there while it
    // runs.
    struct RecompNet {
        std::optional<recompnet::Way> way;
        QStringList args;
        std::optional<recompnet::Announcement> announce;
    };
    bool playRecomp(const QString &name, const RecompEngine &engine, const RecompNet &net);
    // The game's program, the engine there and not being replaced, the set
    // still in the folder; "" with m_lastError saying why not.
    QString recompReady(const QString &name, const RecompEngine &engine);
    // The program started on rom (the set's file, or its copy).
    bool startRecomp(const QString &name, const RecompEngine &engine, const QString &program, const QString &rom,
                     const RecompNet &net);
    // The game waiting on its set's copy, its engine, and how it is played
    // over the network.
    struct PendingCopy {
        QString game;
        QString engine;
        RecompNet net;
    };
    std::optional<PendingCopy> m_pendingCopy;
    QString m_preparing;
    // A game of the engine playing, or waiting on its copy: its programs
    // and its copies are not to be replaced or taken away.
    bool recompBusy(const QString &id) const;
    // What a recomp game's end says, from its exit code and output.
    QString recompNotice(const RecompEngine &engine, int exitCode, const QString &reason) const;
    // A set's figures for it: MAME's of the set; for a set MAME doesn't
    // know, FinalBurn Neo's list's size with its parent's refresh rate where
    // MAME knows the parent at that size (a hack or a later version of a
    // game on the same board), else no rate.
    mame::Machine ownModeFigures(const QString &set) const;
    // Where osdos_keepmode.so is: setKeepModeLibrary()'s, else beside the
    // app; "" where there is none.
    QString keepModeLibrary() const;
    // The relay a game hosted online goes through, by RetroArch's name: the
    // one saved, else relayForTimeZone()'s.
    QString relay() const;
    // relayForTimeZone()'s, whatever is saved.
    QString zoneRelay() const;
    // The line the app's log has of a network game as it ends, after
    // "arcade: network game: ": the set, how it was played (hosted or
    // joined, online through which relay, or on the LAN with which LAN
    // Sync), how long, and what RetroArch's log said of it
    // (libretro::NetplaySummary).
    QString networkGameLine(const libretro::NetplaySummary &summary) const;
    // The monitor a game is played on, "Turned Right" or "Turned Left" for
    // one on its side, which its picture is turned against: Settings →
    // Screen → Rotation, a monitor that stays turned; else the game's own,
    // from its options (monitorChoices()); else, for a vertical game,
    // Emulator Video → Vertical Games, a monitor turned for it.
    QString monitorFor(const QString &set) const;
    // Settings → Screen → Rotation turned ("Turned Right", "Turned Left"), a
    // monitor that stays turned; "" for Horizontal.
    QString screenMonitor() const;
    // A game's shape on the glass, its width over its height: FinalBurn
    // Neo's list's, else 3:4 for a vertical one (machineOf(), else the
    // list of the recomp engine that plays it), else 4:3.
    double gameAspect(const QString &set) const;
    // A game started in RetroArch with FinalBurn Neo, the checks play() makes
    // of every game made: alone, hosted online or joining a room. Online,
    // this machine's players take the game's ports: a host's from 1
    // (hostPorts()), a room of the lobby's RetroArch's own, the first free.
    // On the local network a game is hosted on OSD/OS's LAN core where there
    // is one (playsOnLanCore(), libretro::lanCorePath()), and a room is
    // joined with the core it is hosted with: lanCore, that one. On it every
    // controller here takes a port, a host's from 1, joining portsGiven from
    // portsFrom as its host's OSD/OS gave them (0 for none left, -1 for no
    // answer: RetroArch's own), and the core seats the players in the order
    // they press COIN or START; on FinalBurn Neo's own core one port a
    // machine, its player 1's. A machine joining plays on the layout its host
    // said (libretro::Launch::layout; a host chooses its own by its players,
    // libretro::hostLayout()). Over the network, password is the game's
    // (libretro::Launch::password).
    // On TAD reComp's core (core Core::Tad), which plays its sets and their
    // mods (tadHas()), every machine's players take a port each, as on the
    // LAN core, the ports being the game's players in order; else on
    // FinalBurn Neo's, or joining a room of it, the LAN core's (Core::Lan).
    bool playRetroArch(const QString &name, libretro::Launch::Netplay netplay = libretro::Launch::Netplay::None,
                       const QString &joinAddress = QString(), int portsFrom = -1, int portsGiven = 0,
                       libretro::Launch::Layout layout = libretro::Launch::Layout::Classic,
                       libretro::Core core = libretro::Core::FbNeo, int credits = 0,
                       const QString &password = QString());
    // Whether set is hosted on the local network on OSD/OS's LAN core
    // (libretro::lanCorePath()): every game where there is one, and a CV1000
    // game always (none there, it can't be hosted).
    bool playsOnLanCore(const QString &set) const;
    // Whether a set is one of Cave's CV1000 board's (FinalBurn Neo's
    // cave/d_cv1k.cpp), which plays on the local network on OSD/OS's LAN
    // core alone.
    bool isCv1000(const QString &set) const;
    // Why set can't be hosted (hosting) or joined over the network on this
    // machine, on OSD/OS's LAN core (lanCore) or on
    // FinalBurn Neo's: the memory it needs (setMemory()); "" where it can.
    QString netplayTooBig(const QString &set, bool lanCore, bool hosting) const;
    // Why set can't be hosted (hosting) or joined over the network from
    // here on TAD reComp's core (core Core::Tad): the core not here, the set
    // not in the folder, or not one it plays as a zip (tadHas()). Else as a
    // game of FinalBurn Neo's: FinalBurn Neo not installed, the
    // set not in the folder, a folder of files, not one of its list or not
    // named as it looks for it, files of it missing as Check ROMs found, or
    // not the memory for it on the core it plays on (netplayTooBig()); ""
    // where it can. Whether OSD/OS's LAN core is here is the caller's to
    // know: a room on it is listed without it, saying so (roomInfo()).
    // canHost(), canHostLan(), Playable Online, the rooms listed, what a
    // room says and starting one over the network all go by it.
    QString netplayRefusal(const QString &set, libretro::Core core, bool hosting) const;
    // The core a game hosted over the network plays on: TAD reComp's where
    // it plays the game here (engineOf()), else FinalBurn Neo's.
    libretro::Core hostCore(const QString &set) const;
    // How many players set plays at once, as MAME says (up to
    // libretro::kMostPorts); 0 for a game MAME doesn't know.
    int gamePlayers(const QString &set) const;
    // Whether set has five buttons or more, by MAME's own list of them
    // (modules/arcade/five-button-sets.txt, scripts/make-five-button-sets.py),
    // read once as it is first asked: on Game Buttons' Auto, the game plays
    // on Fighting 6's row, else Neo Geo 4's (controllers::ArcadeBinds). A
    // clone not in it, as one newer than the list is, is as its parent; any
    // other set not in it has four buttons or fewer for this.
    bool manyButtons(const QString &set) const;
    // The ports this machine's players take hosting set online: up to the
    // last player with a controller (libretro::localPorts()), but one fewer
    // than the game plays at once, so that a machine joining has a port
    // (one on the local network, playRetroArch()). With
    // most, the game's ports: as many as it plays at once, or
    // libretro::kMostPorts for a game MAME doesn't know the players of
    // (FinalBurn Neo's list doesn't say), taken for one of six.
    int hostPorts(const QString &set, int *most = nullptr) const;
    // A LAN game joined once its host's OSD/OS has said which port this
    // machine's player 1 takes (LanRooms::askForPorts()), or hasn't
    // (startPendingJoin() with no ports); running() meanwhile. Not started
    // after all, it is said so as a game that ended (finished(),
    // failed_to_start, without the last game's output), the Play screen
    // having been told it started. The ports are given back to the host's
    // OSD/OS as the game ends (LanRooms::releaseClaimed()).
    struct PendingJoin {
        QString game;
        QString joinAddress;
        QString host;
        // Hosted with OSD/OS's LAN core (libretro::kLanCoreName), TAD
        // reComp's or FinalBurn Neo's.
        libretro::Core core = libretro::Core::FbNeo;
        // The room's password as typed, "" for none: in memory alone, while
        // the host's OSD/OS is asked.
        QString password;
    };
    // layout: the host's, as it said before the ports (Classic for none).
    void startPendingJoin(const std::optional<libretro::PortRange> &ports, libretro::Launch::Layout layout);
    // Over the network, RetroArch's log read every so often as the game
    // starts, and joining as long as it goes on (libretro::NetplayLog): at
    // the netplay error it would play on alone after, or the host leaving,
    // the game is stopped, and the end says why (fbneoNotice()).
    void watchNetplay();
    // The credits bought, put in a FinalBurn Neo game played alone as MAME's
    // script puts them in (libretro::coinDown()): RetroArch's log read every
    // so often until the game runs, then player 1's coin pressed through its
    // network RetroPad (Launch::coinPort), a message every kCoinTickMs.
    // stopCoins() as the game ends, or once they are in.
    void feedCoins();
    void stopCoins();
    // The Online Games folder's entries: the rooms, or a line saying why
    // there are none.
    QVariantList roomEntries() const;
    // What Online Games says of the lobby while it lists no game, as
    // filterStatus(): still being read, why it couldn't be, or that no one
    // there hosts a game of the folder's.
    QVariantMap lobbyStatus() const;
    // The LAN Games folder listed again, and the Arcade screen's filter with
    // it, once its entries (the rooms, their lines, or why there are none)
    // are other than they were.
    void showLanRooms();
    // The LAN Games folder's entries, as roomEntries().
    QVariantList lanRoomEntries() const;
    struct LanEngine;
    // What the line under the list says of a room: who hosts it and at
    // which address, its file, and its core's and RetroArch's versions
    // against ours, where both are known; of one that isn't here, what there
    // is to download of it (files) in its file's place.
    QString lanDetail(const libretro::Room &room, const QList<lanfiles::File> &files,
                      const std::optional<LanEngine> &engine) const;
    // What is said of a room, the lobby's or one the local network answered
    // with, for the RetroArch Lobby page and the Arcade screen's box:
    // lobby()'s entry for it (its title, ROM, set, CRC, core and versions,
    // host, how it is reached, when it was hosted as of now, whether it can
    // be joined from here and why not), its core's version and RetroArch's
    // matched against ours as given (yourCore and yourRetroArch, "" where
    // not known), FinalBurn Neo ready or not.
    QVariantMap roomInfo(const libretro::Room &room, const QDateTime &now, bool ready,
                         const QString &yourCore, const QString &yourRetroArch) const;
    // The name the others see in a game: Online Name; else, on the local
    // network, this device's (two cabinets there told apart by it), online
    // the RetroAchievements account's, or OSD-OS.
    QString nickname(bool lan) const;
    // The name a recomp engine's program is given (--net-name): Online Name
    // as typed; else, on the local network, this device's; else none, and
    // its program goes by its own. Never an account's: a project's service
    // is sent nothing its program wouldn't send.
    QString recompName(bool lan) const;
    // The frames a player's buttons are held back in a recomp engine's game
    // over the network (recompnet::Play::delay), as Recomp Input Delay says:
    // a number as chosen; Auto, on the local network 1 on a cable and 2 over
    // Wi-Fi, which leave the machines next to nothing to guess, so no
    // correction of the game (a rollback) throws away the sound of the
    // frames it plays again, nor runs them on the Pi's time; online -1, the
    // game's own, as no one can tell beforehand how far away the other is.
    int recompDelay(bool lan) const;
    // The recomp engine a game is played in over the network (netEngine()),
    // nullptr for RetroArch's.
    const RecompEngine *netRecomp(const QString &set, bool lan) const;
    // Whether a recomp engine installed here plays online, or on the local
    // network (lan): Online Games and LAN Games are there without FinalBurn
    // Neo.
    bool recompPlaysNet(bool lan) const;
    // A recomp engine's game hosted from here, online or on the local
    // network (hostGame(), hostLanGame()).
    bool hostRecomp(const QString &set, const RecompEngine &engine, bool lan, const QString &password);
    // A recomp engine's room joined, or watched (joinRoom(), joinLanRoom()).
    bool joinRecomp(const RecompEngine &engine, const QString &set, recompnet::Play play);
    // The version of an engine installed here, as its SOURCE.txt names its
    // tag, else the one pinned: what a room's must be for the two to play.
    QString recompVersion(const RecompEngine &engine) const;
    // Its SOURCE.txt's tag alone, "" for none or an engine not installed:
    // read once while programs() holds (Programs::recompVersions).
    QString recompSourceVersion(const RecompEngine &engine) const;
    // The version its programs go by online, which a match in its service's
    // list has where they made it: recompVersion()'s, or the one its
    // SOURCE.txt gives (recomp::installedOnlineVersion()).
    QString recompOnlineVersion(const RecompEngine &engine) const;
    // What the engine's installed programs read a set as: the row's kinds
    // (recomp::Project::romFormats) for the version this OSD/OS pins; for any
    // other download, which its page offers to update, the same without
    // "7z", a .7z set unpacked aside for it as before CPS-2 Recomp 2.2.0 and
    // SF3comp 0.3.0, which read none.
    QStringList recompFormats(const RecompEngine &engine) const;
    // The engine whose download is under way, if one is: one at a time.
    const RecompEngine *recompDownloading() const;
    // The first engine waiting for its download, started.
    void startWaitingRecomp();
    // The folder's set an engine plays as its game of that id (a program's,
    // "sfa2"), its check passed: the one named (preferred, a host's) where
    // it is one, else the first; "" for none. For an engine that isn't here,
    // which checks nothing, one it knows by its list.
    QString recompSetOf(const RecompEngine &engine, const QString &game, const QString &preferred = QString()) const;
    // Why a room in an engine that isn't here can't be joined, and where it
    // is downloaded.
    QString recompMissing(const RecompEngine &engine) const;
    // A recomp room's row, Online Games' (a match of the engine's lobby) or
    // LAN Games' (room, one another OSD/OS announced); none for one this
    // machine doesn't list.
    std::optional<QVariantMap> recompMatchRow(const RecompEngine &engine, const recompnet::Match &match, int id) const;
    std::optional<QVariantMap> recompLanRow(const libretro::Room &room) const;
    // Each installed engine's lobby read (refreshRooms()), and the matches it
    // listed as last read put in order, with their ids.
    void readRecompLobby(RecompEngine &engine);
    void takeRecompLobby(RecompEngine &engine, QNetworkReply *reply);
    // An engine's lobby forgotten, the read under way stopped (Online Play
    // off, the engine taken away).
    void forgetRecompLobby(RecompEngine &engine);
    // Online Games' Join by Code row (kJoinByCodeRoom) as filterRooms()
    // lists it; nothing where it isn't offered (codeEngines() none, Online
    // Play off).
    std::optional<QVariantMap> codeRow() const;
    // An engine's service's answer to the code looked up (lookUpCode()),
    // taken into m_codeLookup; once every service has answered, what they
    // said (codeLookedUp()).
    void takeCodeAnswer(const QString &engine, QNetworkReply *reply);
    QVariantMap codeVerdict() const;
    // The lookup under way dropped, its requests stopped (cancelCodeLookup()).
    void dropCodeLookup();
    // Our own RetroArch's version (`retroarch --version`, RetroArch.app's
    // from its bundle) and FinalBurn Neo core's (a copy of the app run with
    // --core-info), each read again once its file is another, none given
    // meanwhile, and once more after a read stopped before it said it: what
    // the lobby's rooms are matched against.
    void readOwnVersions();
    // RetroArch and MAME that OSD/OS downloaded (Windows) and that are older
    // than the versions every machine plays with (scripts/engines.env) are
    // downloaded again at those versions, as soon as their own versions are
    // known; a download that failed is tried again as a recomp engine's is
    // (raiseRecomps()), its page saying so.
    void raiseOwnDownloads();
    struct Raise {
        bool raising = false;   // the download under way is a raise's
        bool waits = false;     // it failed, till m_raiseRetry
        bool done = false;      // in place: not again this run, whatever version it says it is
        int failures = 0;
    };
    Raise m_retroarchRaise;
    Raise m_mameRaise;
    // A raise that failed: counted, but where the server never answered (no
    // network yet, a Pi's clock not set yet), and tried again after a while;
    // or given up on for this run (true), after a few or where it would fail
    // the same way (no room on the disk).
    bool raiseGivenUp(int &failures, const ProgramInstaller &installer);
    // A download of RetroArch or MAME (name, version) over, a raise's or one
    // asked for on its page: what its page says of it.
    QString raiseEnded(Raise &raise, bool ok, const ProgramInstaller &installer, const QString &name,
                       const QString &version, const QString &message);
    // Each recomp engine downloaded before whose version is older than the
    // one this OSD/OS pins (scripts/engines.env), as after an update that
    // raised its pin, downloaded again at that version (downloadRecomp(),
    // one at a time, the user's folder carried over), as the backend
    // starts or, beside a game, once it ends; with the Arcade module on
    // (else once it is turned on). A download that failed (a cold boot's,
    // before the network is up) is tried again at the next chance, the
    // Arcade screen opened (refresh()) among them, and after a while
    // (m_raiseRetry), a few times a run where the server answered, and said
    // in the log only, nobody having asked for it, till it is given up on:
    // the engine's page then says why. An engine that is on and isn't here
    // (OSD/OS Setup's, a download that failed) is downloaded likewise; one
    // that is off and here rises too, so that it is ready to be turned on.
    // Never the programs a package brings, which rise with the package.
    void raiseRecomps();
    // The engines this version of OSD/OS offers here that the one before
    // didn't ("recomp_known" has theirs) turned on, and so downloaded, where
    // the user plays in one downloaded before; once a run. Nothing the first
    // time, when all are new.
    void takeNewRecomps();
    bool m_recompsTaken = false;
    // Which engines are on was changed: before, m_recompOn until then. Those
    // on and not here downloaded, a download of one off stopped, the lists
    // and the checks as they are now.
    void turnRecomps(const QVariantMap &before);
    // Where the disk is short (ProgramInstaller::kRoomyBytes), the engines'
    // programs that are there whole are packed (recomp::packProgram()), a
    // third of their size, off the app's thread and stopped by a game: true
    // while they are, and what waited (a download, a raise) goes on once
    // they have been.
    bool makeRecompRoom();
    // setScreenTaken(), the moment after the screen is free over.
    void followScreen(bool taken);
    bool    m_screenTaken = false;
    QTimer *m_screenFree = nullptr;
    static constexpr int kScreenFreeMs = 15000;
    std::shared_ptr<background::Pace> m_packing;   // while they are: its end() stops it
    QFuture<QString> m_packed;
    bool m_packFailed = false;                     // not tried again this run
    // How many times a run an engine's download may be cut short as it is
    // raised before it is left till the next run, or asked for on its page.
    static constexpr int kRecompRaiseTries = 3;
    // Tried again on its own after a failure too, the first time a minute
    // later, then twice as long each time, a quarter of an hour at most.
    static constexpr int kRaiseRetryMostMs = 15 * 60 * 1000;
    QTimer *m_raiseRetry = nullptr;
    int m_raiseRetryFirstMs = 60 * 1000;
    int m_raiseRetryMs = m_raiseRetryFirstMs;
    // program's answer to arguments given to take as it ends, however it
    // does (it couldn't start, or was stopped after a while: timedOut), then
    // roomsChanged(); the process, till then.
    QProcess *askVersion(const QString &program, const QStringList &arguments,
                         const std::function<void(const QByteArray &output, bool timedOut)> &take);
    // The joypad drivers the RetroArch at program has, for the game's config
    // (libretro::Launch::joypads), read once for each file (its fileStamp()):
    // on a Mac from the libraries it loads (libretro::machOLibraries()), on
    // Windows none read (RetroArch's builds there all have SDL2), elsewhere
    // asked of it (--features), a few seconds at most.
    libretro::JoypadDrivers joypadDrivers(const QString &program);
    // RetroArch's folder in <data>/arcade, and its config and log there.
    QString retroarchHome() const { return m_home + QStringLiteral("/retroarch"); }
    // fbneoPlays() but for FinalBurn Neo being ready, asked once for many.
    bool fbneoHas(const QString &set) const;
    // Whether TAD reComp plays set, ready or not: one of its sets, or a mod
    // of one (isTadMod()), as a zip of the folder.
    bool tadHas(const QString &set) const;
    // Whether set is a mod of one of TAD reComp's sets (libretro::tadModOf()),
    // a zip of the folder: a game of its own, which TAD reComp alone plays,
    // described as its set is (tadModMachine()).
    bool isTadMod(const QString &set) const;
    // A mod's machine: its set's (MAME's or FinalBurn Neo's), its name
    // after the game's, as many players as six with TAD reComp's native
    // program in its zip (libretro::kTadNativeProgram), else its set's.
    mame::Machine tadModMachine(const QString &set) const;
    // engineOf() with FinalBurn Neo's being ready and MAME's being there
    // asked once for many; with `choice`, as though it were the game's
    // choice of engine ("" for Auto).
    QString engineFor(const QString &set, bool fbneoUsable, bool haveMame,
                      const std::optional<QString> &choice = std::nullopt) const;
    // openList's engine, where it plays the set and the game has no choice of
    // its own that still plays it; "" otherwise. With `choice`, as
    // engineFor()'s.
    QString listEngine(const QString &set, const std::optional<QString> &choice = std::nullopt) const;
    // TAD reComp's core plays the set here.
    bool tadHere(const QString &set) const;
    // MAME or FinalBurn Neo, whichever plays the game where no recomp
    // engine does (engineFor()'s rest, `chosen` its choice in the game's
    // options).
    QString emulatorFor(const QString &set, const QString &chosen, bool fbneoUsable, bool haveMame) const;
    // The arguments that stand the game's picture upright on its monitor
    // (monitorFor()) in a recomp engine's programs, by its list's turn, else
    // MAME's (recomp::turnArguments()): none for a monitor as it is;
    // std::nullopt where they can't.
    std::optional<QStringList> recompTurn(const QString &engine, const QString &set) const;
    // How a recomp engine's programs draw a game: its figures, the list's
    // over MAME's or FinalBurn Neo's; standing, a vertical one stood up on
    // the screen as it is; across, its lines along the screen's (a game
    // across, or a vertical one on a monitor on its side), which can be
    // told of an arcade monitor. Neither where no list knows its turn.
    struct RecompPicture {
        mame::Machine figures;
        bool standing = false;
        bool across = false;
    };
    RecompPicture recompPicture(const recomp::Game &game, const QString &set, const std::optional<QStringList> &turn) const;
    // The figures and columns its own mode is made of (ownModeFor()): a
    // vertical game's stood up on pixels that are square on the glass.
    static std::pair<mame::Machine, int> recompOwnFigures(const RecompPicture &picture, double glass);
    // Its row's "crt" on a mode of that size at the display output's refresh
    // rate (recomp::crtArguments()), on the console, for a game whose lines
    // lie along the screen's.
    QStringList recompCrt(const recomp::Project &project, const recomp::Game &game, const RecompPicture &picture,
                          const QSize &mode) const;
    // Game's Own Mode on Auto, where the display output's mode would show its
    // programs' menu or picture far too narrow: the output's mode with that
    // many pixels across instead, everything else of it as it is
    // (DisplayHandoff::setColumns()), so that a monitor that holds the menus
    // holds the game. 1920 where its programs then take the mode for an
    // arcade monitor's, with crt their arguments for one; else as many as
    // make its pixels square. 0 for none.
    struct ScreenColumns {
        int across = 0;
        QStringList crt;
    };
    ScreenColumns recompColumns(const recomp::Project &project, const recomp::Game &game,
                                const RecompPicture &picture) const;
    // A recomp engine's programs can show the game upright on its monitor
    // (recompTurn()) and near its shape on the screen's mode: not where they
    // would draw it far too narrow (recomp::squeezed()).
    bool recompDraws(const QString &engine, const QString &set) const;
    // The screen's glass wide to its height as Screen Shape has it: 4:3,
    // 16:9, or 0 for its pixels as square.
    double screenGlass() const;
    // A setting only FinalBurn Neo serves is on (Online High Scores, Online
    // Play, LAN Play): Auto then plays a game it has in it, but one a recomp
    // engine plays (engineFor()).
    bool fbneoWanted() const { return m_achievements || m_onlinePlay || m_lanPlay; }
    // What Check ROMs last found of a set, while it holds: its archives, its
    // parent's and those it takes ROMs from as they were (m_stamps); nullptr
    // for none.
    const romcheck::State *romStateOf(const QString &set) const;
    // A set's files whole (1), not (-1) or not known (0) for MAME, while the
    // MAME it was checked with is the one there; for FinalBurn Neo, while
    // its list is.
    int mameRoms(const QString &set) const;
    int fbneoRoms(const QString &set) const;
    // Whether set works in MAME, and in FinalBurn Neo, by each one's own word
    // on its driver: false for a "preliminary" one alone, true for a set it
    // doesn't know or hasn't answered for.
    bool mameWorks(const QString &set) const;
    bool fbneoWorks(const QString &set) const;
    // Whole in neither engine that knows it, as last checked.
    bool romsIncomplete(const QString &set) const;
    // A set Check ROMs looks at: one recognised, not a BIOS set or a device.
    bool romCheckable(const QString &set) const;
    // What a game lacks, for its Game Details: "" when nothing is known
    // missing.
    QString romsDetail(const QString &set) const;
    // The check asked for (checkRoms()), once the folder has been read and
    // MAME has answered for every set of it; nothing before then, or with
    // none asked for.
    void startRomCheck();
    // MAME's part of a check goes on once nothing else of MAME's, nor a
    // game, is running (mameMayRun()); one that waited for MAME's answers
    // starts.
    void resumeRomCheck();
    // MAME let run again after a game, MAME's download or a game that didn't
    // start: the sets it was still to be asked about, held meanwhile, then a
    // check's. Neither while MAME may not run (mameMayRun()), which goes on
    // with both once that ends.
    void resumeMame();
    void romCheckDone(const romcheck::Results &results);
    // The favourites OSD/OS Setup brought ({ "favorites": [sets] }), added
    // once the games have been read, then gone (takeSetupFavorites()); kept
    // for the next start where the list couldn't be saved.
    QString setupFavoritesPath() const { return m_home + QStringLiteral("/favorites-setup.json"); }
    void takeSetupFavorites();
public:
    // The favourites OSD/OS Setup brought (favorites-setup.json, written as
    // the app started or pasted), added once the games have been read.
    void afterReadTakeSetupFavorites();
private:
    // What work off the app's thread found, handed to `then` on the app's
    // thread while the backend lives. Not QFuture::then(this, …): on Qt 6.4
    // a continuation whose object has gone by the time the work ends stops
    // at an assertion (a check of the games still going as the backend is
    // destroyed). The watcher is the backend's, and goes with it; the work
    // ends on its own, keeping nothing of the backend's.
    template<typename T, typename F>
    void whenDone(QFuture<T> future, F then) {
        auto *watcher = new QFutureWatcher<T>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [watcher, then]() mutable {
            watcher->deleteLater();
            then(watcher->result());
        });
        watcher->setFuture(std::move(future));
    }
    // catver.ini into <data>/arcade, for the games' genres, and the folder
    // read again with it; once at a time, and tried again by itself after
    // one that failed.
    void downloadGenres();
    // The folder read now, or after the read under way.
    void readAgain();

    // How long each game has been played: playtime.json, read when first
    // needed.
    qint64 playTimeOf(const QString &set);
    void addPlayTime(const QString &set, qint64 seconds);

    // The app's startup favourite's set, while it is one of this module's
    // games; "".
    QString startupSet() const;
    // play_at_startup made what the app's startup favourite is.
    void syncStartupGame();

    QString m_appRoot;
    QString m_dataRoot;
    QString m_home;               // <data>/arcade: MAME's keeping
    mutable std::optional<QSet<QString>> m_fiveButtonSets;   // manyButtons()
    // The mods' machines as machineOf() last made them (tadModMachine()), a
    // node each, so that one handed out stays where it is; and whether a
    // mod's zip has TAD reComp's native program, by the zip's stamp.
    mutable std::map<QString, mame::Machine> m_modMachines;
    mutable QHash<QString, std::pair<QString, bool>> m_tadNative;
    AppCore *m_appCore = nullptr;
    ScriptLauncher *m_launcher = nullptr;
    DisplayHandoff *m_handoff = nullptr;
    // The player told that this screen takes no mode of a game's own.
    bool m_modesIgnoredTold = false;
    // The system around a game: its CPU governor (GameSystem.h).
    GameSystem *m_gameSystem = nullptr;

    // Settings.
    QString m_gamesFolder;
    bool    m_hideBootlegs = false;   // Hide Hacks and Bootlegs
    bool    m_hideIncomplete = false; // Hide Incomplete Games
    QSet<QString> m_hiddenRegions;    // Regions: the ids turned off
    bool    m_highScores = true;
    QString m_video;              // "" for MAME's own (mame.ini's)
    QString m_screenShape;        // Emulator Video: "4:3", "16:9", "Square Pixels"; "" for Auto
    QString m_integerScale = QStringLiteral("Off"); // "On", "Off" or "Auto" (on a tube)
    bool    m_fitScreen = false;  // Game Picture: Fit to Screen rather than Original
    QString m_verticalMonitor;    // Vertical Games: "Turned Right", "Turned Left"; "" for Horizontal
    bool    m_tube = false;       // setScreen()'s
    QSize   m_screenSize;
    double  m_screenRefresh = 0;
    QString m_drmFolder = QStringLiteral("/sys/class/drm");
    QVariantMap m_menuFilters;    // Menu Filters: filter id → shown
    bool    m_achievements = false;   // Online High Scores: RetroAchievements
    bool    m_onlinePlay = false;
    QVariantMap m_engines;        // set → "mame" or "fbneo", as its options chose
    QVariantMap m_recompOn;       // recomp engine's id → on or off, as turned
    QVariantMap m_recompMenu;     // recomp engine's id → its list on the main menu
    bool m_recompRowsAsked = false;   // recompRows(): a page shows them
    QVariantMap m_difficulties;   // set → its difficulty's setting, as its options chose
    QVariantMap m_monitors;       // set → "Turned Right" or "Turned Left", as its options chose
    QString m_onlineName;         // the name the others see ("" for nickname()'s own)
    QString m_relay;              // the relay a hosted game goes through, as saved ("" for relay()'s own)
    // Emulator Video → Frame Buffers ("Auto", "Two", "Three"), Sound Buffer
    // ("Auto", "RetroArch's"), Show Ping, and MAME Vsync ("Auto", "On",
    // "Off"); "" for nothing saved, Auto.
    QString m_frameBuffers;
    QString m_soundBuffer;
    bool    m_showPing = false;
    libretro::Stats m_stats = libretro::Stats::Off;   // Show Stats
    QString m_mameVsync;
    // Emulator Video → Game's Own Mode: for every game, for none, or (Auto,
    // unless it is set) no other mode than the display output's, but on
    // other columns for a recomp engine's game that it would show squeezed
    // (recompColumns()); the monitor's ranges it makes each mode within
    // (setMonitor()), and a test's osdos_keepmode.so (setKeepModeLibrary()).
    enum class OwnModes { Auto, On, Off };
    OwnModes m_ownMode = OwnModes::Auto;
    QString m_monitor;
    QString m_keepModeLibrary;
    board::Family m_board = board::family();   // setBoard()
    std::optional<QString> m_timeZone;         // setTimeZone()
    std::optional<bool> m_overWifi;            // setOverWifi()
    bool    m_lanPlay = false;
    // Settings → Arcade → LAN Sync: a game hosted here has the machines
    // joining follow this one (Smooth), or each play ahead (Responsive).
    bool    m_lanFollow = true;
    // Settings → Arcade → Recomp Input Delay: frames, -1 for Auto.
    int     m_recompDelay = -1;

    // The RetroAchievements account RetroArch plays under, and its key's.
    RetroAchievementsAccount *m_account = nullptr;

    FbneoInstaller *m_installer = nullptr;
    ProgramInstaller *m_retroarchInstaller = nullptr;
    ProgramInstaller *m_mameInstaller = nullptr;
    QUrl m_mameArchive;   // setMameArchive()
    QString m_mameArchiveSha256;
    QUrl m_fbneoCoreArchive;   // setFbneoCoreArchive()
    // A recomp engine: its project, its download, a test's archive
    // (setRecompArchive()), its removal under way and why either failed;
    // its list of sets (recompCatalog()), and its check of the folder's
    // sets: what it said of each, by set (kept in recomp-<id>-check.json,
    // as it holds while the set's archives are as they were), the check
    // under way, and another wanted once it ends.
    struct RecompEngine {
        recomp::Project project;
        ProgramInstaller *installer = nullptr;
        QUrl archive;
        QString sha256;
        bool removing = false;
        // Its download asked for while another engine's was under way: it
        // starts as that one ends (startWaitingRecomp()).
        bool waiting = false;
        // Its download is a raise (raiseRecomps()), under way or waiting,
        // and how many of its raises failed this run.
        bool raising = false;
        int raiseFailures = 0;
        // Why its download or removal failed (removeFailed: the removal),
        // or what the user should know of a download that is in place
        // (notice).
        QString message;
        bool notice = false;
        bool removeFailed = false;
        mutable std::optional<recomp::Catalog> catalog;
        QHash<QString, recomp::Verdict> verdicts;
        bool verdictsLoaded = false;
        // The kinds of set the verdicts were made for (recompFormats()).
        QStringList verdictsFormats;
        bool checking = false;
        bool checkAgain = false;
        // Online Play: its service (its project's, or setRecompService()'s),
        // its lobby's read under way, the matches it listed as last read and
        // their ids (by code), why it couldn't be read ("" when it could),
        // and whether it has been.
        QString service;
        QNetworkReply *lobbyReply = nullptr;
        QList<recompnet::Match> matches;
        QHash<QString, int> matchIds;
        QString lobbyProblem;
        bool lobbyRead = false;
    };
    // The next recomp room's id (kRecompRoomBase and up).
    int m_recompNextRoom = kRecompRoomBase;
    // A code looked up (lookUpCode()): the code, the services asked that
    // haven't answered yet (by engine id), and what those that have said:
    // the matches that can be joined from here (found: { engine, core,
    // title, set, version, players }), and why another can't (refusals: {
    // kind ("version", "game", "service"), title, message }), each service
    // that doesn't know the code (unknown), and each that couldn't be
    // reached (unreached: why). Kept once answered, for joinCode().
    struct CodeLookup {
        QString code;
        QHash<QString, QNetworkReply *> replies;
        QVariantList found;
        QList<QVariantMap> refusals;
        QStringList unknown;
        QStringList unreached;
    };
    CodeLookup m_codeLookup;
    // A recomp game played over the network: how (none for one played
    // here alone).
    std::optional<recompnet::Way> m_playingRecompNet;
    // The engines, in recomp-projects.json's order, and the system their
    // releases are for (setRecompSystem()).
    std::vector<std::unique_ptr<RecompEngine>> m_recomps;
    QString m_recompOs;
    QString m_recompArch;
    // The engine of that id; nullptr for none.
    RecompEngine *recompOf(const QString &engine) const;
    QString m_openList;     // openList(), an engine's id or ""
    QString m_menuList;     // menuList(), likewise
    // Coin and Start held during a recomp game (PadHold), and the game
    // asked to end for it: its end is the player's, not a stop.
    PadHold *m_padHold = nullptr;
    bool m_recompLeaving = false;
    // Ended by leaveGame(): played out, not stopped.
    bool m_leaving = false;
    // Player 1's Select / OK, as last told (setMenuSelect()).
    QStringList m_menuSelect;
    // The folder's sets each engine knows checked, off the app's thread:
    // those whose archives are as they were at the last check keep what it
    // said (the file read once, as the first check starts); every other
    // read for its files' CRC-32s. Started as the folder has been read and
    // as an engine is installed; with one not installed, what it said is
    // forgotten.
    void startRecompChecks();
    void startRecompCheck(RecompEngine &engine);
    QString recompCheckFile(const RecompEngine &engine) const {
        return m_home + QStringLiteral("/recomp-") + engine.project.id + QStringLiteral("-check.json");
    }
    // The system's release as setRecompSystem() has it ("" for none).
    QString recompSystem() const;
    // An engine's download's folder: <data>/arcade/<its id>.
    QString recompFolder(const RecompEngine &engine) const;
    // The package's own programs of it, where it brings them: their folder
    // (recomp::packagedFolder() under libretro::packageLibraryFolder()),
    // holding the program of one of its list's games at least; "" where it
    // doesn't. Looked at with the programs (programs().recompPackaged).
    QString recompPackagedFolder(const RecompEngine &engine) const;
    // The folder its programs are started in, and a game's program, by its
    // id: the package's, else the download's for this system.
    QString recompProgramsFolder(const RecompEngine &engine) const;
    QString recompProgram(const RecompEngine &engine, const QString &id) const;
    // Its version here has a program for the game (its id): looked for once
    // while the programs hold (Programs::recompHas).
    bool recompHas(const RecompEngine &engine, const QString &game) const;
    // The list of the sets it plays: its sets file beside the app's
    // modules/arcade/recomp-projects.json.
    QString recompCatalogPath(const RecompEngine &engine) const;
    // Whether its release can be downloaded here: one for this system with
    // engines.env's SHA-256 for its archive, and the list of its sets with
    // the app (an app without it, as a test's, has none of it).
    bool recompDownloadable(const RecompEngine &engine) const;
    // What its row says of it (recompRows()), what is asked before it is
    // downloaded (recompInfo()'s ask), and the rows sent again.
    QVariantMap recompRow(const RecompEngine &engine) const;
    static QVariantMap recompQuestion(const RecompEngine &engine);
    void showRecompRows();
    // Whether it is offered here: downloadable, or its programs the
    // package's (with the list of its sets).
    bool recompOffered(const RecompEngine &engine) const;
    RetroAchievements *m_retroAchievements = nullptr;
    // madeSets(), by filter, made again once gamesChanged() or invalidate()
    // says the filters may hold other games.
    mutable QHash<QString, QStringList> m_madeSets;
    // What Search looks for (setSearch()), searchTexts() and searchRows().
    QString m_search;
    mutable QStringList m_searchTexts;
    mutable QStringList m_searchRows;
    mutable bool m_searchFound = false;

    // The netplay lobby: its rooms that can be joined as last read, every
    // room, why it couldn't be read ("" when it was), whether it has been,
    // and the read under way.
    QNetworkAccessManager *m_nam = nullptr;
    QNetworkReply *m_lobbyReply = nullptr;
    // Plain HTTP, as RetroArch itself reads and announces to it
    // (FILE_PATH_LOBBY_LIBRETRO_URL): the lobby answers no HTTPS. What it
    // says is taken as anyone could have written it (readWholeLobby()), and
    // a room reached straight is joined only at an address on the internet.
    QUrl m_lobbyUrl{ QStringLiteral("http://lobby.libretro.com/list") };
    QList<libretro::Room> m_rooms;
    QList<libretro::Room> m_lobby;   // every room, m_rooms among them
    QString m_roomsProblem;
    bool    m_roomsRead = false;
    // Our own RetroArch's and FinalBurn Neo core's versions, which the
    // lobby's rooms are matched against ("" where not known), each read once
    // for the file it is of (its fileStamp()), the reads under way, and the
    // files a read of took too long once.
    QString m_retroarchVersion;
    QString m_retroarchVersionOf;
    QString m_coreVersion;
    QString m_coreVersionOf;
    // OSD/OS's LAN core, which LAN Games' rooms of it are matched against
    // (libretro::lanCorePath()), and TAD reComp's core, which both lists'
    // rooms of it are.
    QString m_lanCoreVersion;
    QString m_lanCoreVersionOf;
    QString m_tadCoreVersion;
    QString m_tadCoreVersionOf;
    qint64 m_memory = -1;  // setMemory()
    QPointer<QProcess> m_versionRead;
    QPointer<QProcess> m_coreInfoRead;
    QPointer<QProcess> m_lanCoreInfoRead;
    QPointer<QProcess> m_tadCoreInfoRead;
    QSet<QString> m_slowVersions;
    QStringList m_coreInfoCommand;
    int m_versionReadMs = 0;
    // joypadDrivers()' last answer, and the stamp of the file it is of.
    libretro::JoypadDrivers m_joypadDrivers;
    QString m_joypadDriversOf;
    // LAN Play's sockets: the rooms on the local network, and the ports a
    // game hosted there gives the machines joining it (LanRooms); the LAN
    // Games folder's entries as the views were last told of them; and the
    // join waiting for its ports.
    LanRooms *m_lan = nullptr;
    QVariantList m_lanShown;
    std::optional<PendingJoin> m_pendingJoin;
    // Settings → Arcade → Share Games on LAN, and the game hosted here sent
    // to the machines that haven't it (LanFileServer), each hosted game a
    // number of its own: its archives are looked for off the app's thread,
    // and may be found once it has ended.
    void serveLanGame(const QString &set, libretro::Core core, const QString &recomp);
    void stopLanFiles();
    bool m_lanShare = true;
    LanFileServer *m_lanFiles = nullptr;
    int m_lanServing = 0;
    // The set, then those FinalBurn Neo's list says its files go on in: its
    // parent, its BIOS. An archive of the folder's (or of its bios folder's)
    // for a set, "" for none.
    QStringList fbneoFamily(const QString &set) const;
    QString archiveOf(const QString &set) const;
    // The sets this machine takes for a room's game, by its own lists: none
    // where the game is here already, or wouldn't play here with them. Of
    // what its host offers, the files that are those and aren't here.
    QSet<QString> lanGameSets(const libretro::Room &room) const;
    QList<lanfiles::File> lanGameFiles(const libretro::Room &room) const;
    // What each of those sets' archives is to hold (lanfiles::wrongIn()), for
    // a thread of its own: FinalBurn Neo's list is read there.
    LanFetch::RomsOf lanGameRoms(const libretro::Room &room) const;
    // The engine a room's game needs that isn't here, where it can be
    // installed from here (downloadRecomp(), downloadRetroArch(),
    // downloadFbneo()) and is then one that plays with its host's: a recomp
    // engine in its host's version, missing or older here, or here and off
    // (setRecompOn()); RetroArch ("retroarch"), or FinalBurn Neo's core
    // ("fbneo"). None where it is
    // here, or can't be had: its room then says why.
    struct LanEngine {
        QString id;
        QString name;
        QString size;    // about: "some 700 MB"; "" for one that is off
        QString here;    // the version here, "" for none
        bool off = false;   // here as it is needed, and off: turned on
    };
    std::optional<LanEngine> lanEngineFor(const libretro::Room &room) const;
    // Whether any engine that plays on the local network could be.
    bool canGetLanEngine() const;
    // What there is to download of a room's game: getInfo's and in words.
    static QVariantMap getInfo(const QList<lanfiles::File> &files, const std::optional<LanEngine> &engine);
    static QString getSays(const QList<lanfiles::File> &files);
    static QString engineSays(const LanEngine &engine);
    // A set's name for one that may not be in the folder.
    QString lanTitle(const libretro::Room &room) const;
    // What each host said of its game, by its room's id, and how often it
    // has been asked (askLanGames(), as the rooms are heard).
    struct LanOffer {
        int asked = 0;
        std::optional<lanfiles::Game> game;
    };
    QHash<int, LanOffer> m_lanOffers;
    void askLanGames();
    void takeLanOffer(const QString &address, const std::optional<lanfiles::Game> &game);
    // The game downloaded, or downloaded last: its room, how it stands
    // ("engine", "getting", "reading" or "failed"), and what lanGame() says
    // of it; the engine installed for it, or last tried (installing: asked
    // for here, not under way before; turnedOn: off until then), and whether
    // its files have been had.
    struct LanGet {
        libretro::Room room;
        QString state;
        QString error;
        QString title;
        QStringList files;
        qint64 size = 0;
        std::optional<LanEngine> engine;
        bool installing = false;
        bool fetched = false;
        bool turnedOn = false;
    };
    std::optional<LanGet> m_lanGet;
    LanFetch *m_lanFetch = nullptr;
    QElapsedTimer m_lanGetSaid;
    void failLanGame(const QString &error);
    // What it needs next: its engine, its files, or to be checked.
    void goOnLanGame();
    // Its engine's download, under way or waiting; and that over.
    bool lanEngineComing() const;
    void onLanEngine();
    void onLanFetched(const QString &error);
    void readForLanGame();
    // The folder read again with it: ready, what it still needs, or why it
    // doesn't play; once a recomp engine has checked its set.
    void checkLanGame();
    // catver.ini's download: from where, under way, when one that failed is
    // tried again (a minute on where the network failed it, then twice as
    // long each time, a quarter of an hour at most: a cold boot's comes up
    // after the app), and why it did, for Menu Filters.
    QUrl m_genresUrl;
    QNetworkReply *m_genresReply = nullptr;
    QTimer *m_genresAgain = nullptr;
    int m_genresAgainMs = 60 * 1000;
    QString m_genresMessage;
    QString m_fbneoMessage;
    QString m_retroarchMessage;
    QString m_mameMessage;

    // The folder's sets, and what MAME said of every set it was asked about.
    QHash<QString, QString> m_sets;
    bool    m_listed = false;     // the folder has been read
    QSet<QString> m_folders;      // sets that are a folder of files
    QHash<QString, QString> m_otherFolders;   // "bios", "samples", "snap" → as named there
    QSet<QString> m_misnamed;     // sets whose file MAME can't open by its name
    QHash<QString, mame::Machine> m_machines;
    QSet<QString> m_unknown;      // sets MAME has no machine of
    QSet<QString> m_unknownBefore;   // and had none of before it was asked again, till it has answered
    QElapsedTimer m_cacheSaved;   // since games.json was last written (saveCache())
    // The machines games.json holds, as read or last written, for the next
    // save: a copy of their own, touched only in m_pictureSaves' tasks, so
    // that no save shares m_machines (an insert would then copy it whole on
    // this thread). What MAME has answered since, which the next save adds
    // to it, and whether that save empties it first (forget()).
    std::shared_ptr<QHash<QString, mame::Machine>> m_savedMachines = std::make_shared<QHash<QString, mame::Machine>>();
    QList<mame::Machine> m_unsaved;
    bool    m_unsavedAfresh = false;
    QString m_identity;           // mameIdentity() the cache was made with
    QString m_build;              // MAME's build, as it says
    bool    m_cacheLoaded = false;
    QHash<QString, QString> m_genres;   // set → genre, catver.ini's
    QString m_genresFrom;         // the catver.ini read: its path, size and time
    // The games' pictures (ArcadePictures), progetto-SNAPS' through ArcadeDB.
    ArcadeDb *m_arcadeDb = nullptr;
    ArcadePictures *m_pictures = nullptr;
    // Where the pictures and their record are saved, one at a time, in the
    // order they came.
    QThreadPool m_pictureSaves;
    // set → its game, as FinalBurn Neo's list describes it (its shape too).
    QHash<QString, mame::Machine> m_fbneoMachines;
    QSet<QString> m_fbneoBios;    // its BIOS sets, which are no games
    QString m_fbneoFrom;          // the list of them read: its path, size and time
    // Check ROMs: the one under way, one asked for that waits for the folder
    // and MAME's answers (startRomCheck()), what the last found, and each
    // archive's stamp now, which what it found is held against.
    RomCheck *m_romCheck = nullptr;
    bool m_romCheckWanted = false;
    romcheck::Results m_roms;
    QHash<QString, QString> m_stamps;
    mutable Index m_index;
    mutable bool  m_indexed = false;

    // The read under way (read()); another to follow it, the list having
    // opened meanwhile; MAME to be asked once it is done (refresh()), about
    // every set when Read the Games Again came meanwhile (rescan()); and what
    // waits for it (afterRead()).
    QFutureWatcher<Read> *m_watcher = nullptr;
    bool m_reading = false;
    // The folders' names as last read (namesOf()), a look at them under way
    // (lookAtNames()), and something known to have changed since the read,
    // which the names wouldn't show.
    QByteArray m_namesRead;
    QString m_programsRead;       // programsStamp() as it was read
    QString programsStamp() const;
    bool m_looking = false;
    bool m_dirty = false;
    static QByteArray namesOf(const QString &folder, const QString &home, const QString &dat);
    void lookAtNames();
    bool m_readAgain = false;
    bool m_scanAfterRead = false;
    bool m_rescanAfterRead = false;
    QList<std::function<void()>> m_afterRead;

    // A -listxml run, a batch of sets at a time. The next waits for a game
    // that is playing to end.
    QProcess *m_scan = nullptr;
    QTimer   *m_scanTimer = nullptr;
    bool        m_held = false;   // MAME asked with no game known: listHeld()
    QStringList m_toAsk;
    QStringList m_asked;
    mame::ListXmlReader m_reader;
    bool m_scanFailed = false;

    // The tree's folders asked for since entriesReady was last sent for them.
    QSet<QString> m_shown;

    QHash<QString, qint64> m_playTime;   // set → seconds
    bool m_playTimeLoaded = false;

    QString m_problem;
    bool    m_folderReadable = true;
    QString m_lastError;
    QString m_playing;
    QString m_playingEngine;      // "mame", "fbneo", "tadrecomp" or a recomp project's id
    libretro::Core m_playingCore = libretro::Core::FbNeo;   // in RetroArch, on which core
    libretro::Launch::Netplay m_playingNetplay = libretro::Launch::Netplay::None;   // FinalBurn Neo's, hosted or joined
    libretro::Launch::LanSync m_playingLanSync = libretro::Launch::LanSync::Follow;  // and how, and through which relay
    QString m_playingRelay;
    bool    m_playingPassword = false;   // with a password (never the password itself)
    // Over the network, RetroArch's log read as it grows (watchNetplay()):
    // how far, the line cut off at its end, and what its lines so far say.
    QTimer     *m_netplayWatch = nullptr;
    qint64      m_netplayLogRead = 0;
    QByteArray  m_netplayLogTail;
    libretro::NetplayLog m_netplayLog;
    // feedCoins()'s: the coins to put in, RetroArch's port for them, how much
    // of its log has been read (and the end of it kept, for a line read in
    // two parts), and when they start going in (-1 until the game runs), by
    // m_coinClock.
    QTimer     *m_coinFeed = nullptr;
    QUdpSocket *m_coinSocket = nullptr;
    int         m_coins = 0;
    quint16     m_coinPort = 0;       // 0: the coin key instead (CoinKey.h)
    bool        m_coinKeyDown = false;
    qint64      m_coinLogRead = 0;
    QByteArray  m_coinLogTail;
    qint64      m_coinsFrom = -1;
    QElapsedTimer m_coinClock;
    QElapsedTimer m_playClock;    // since the game playing started
    bool    m_played = false;
    // setLinkSources()'s, and the last line lanLinkWarning() logged.
    QPointer<QObject> m_linkWifi;
    QPointer<QObject> m_linkBluetooth;
    mutable QString m_linkWarningLogged;
};
