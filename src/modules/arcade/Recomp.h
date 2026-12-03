#pragma once
#include <QHash>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>

// CPS-2 Recomp (github.com/tmcleroy/cps2recomp, GPL-3.0-only), the Arcade's
// third engine: native ports of Capcom's CPS-2 and CPS-1 games, each game's
// 68000 and Z80 programs translated ahead of time to C++ and built into a
// program of its own, each for one exact ROM set (modules/arcade/
// recomp-sets.json). OSD/OS starts a game's program itself, never its
// launcher. Its programs hold the games' translated code, so OSD/OS never
// ships them: Settings → Arcade → CPS-2 Recomp downloads the project's
// release that scripts/engines.env pins, when the user asks, checked against
// its SHA-256 (ProgramInstaller::recomp()), into <data>/arcade/cps2recomp,
// with an empty portable.txt that keeps the programs' settings and saves in
// its user folder there. What is here: where it goes and its programs are
// on each system its releases are for, with nothing of a process or the
// network, so tests/recomp_test.cpp drives it.
namespace recomp {

// The engine's id, as a game's options and Settings' engines keep it.
inline constexpr const char *kEngine = "cps2recomp";

// The release OSD/OS downloads (scripts/engines.env's RECOMP_VERSION).
QString version();

// The system a release is for, by the name its archive carries:
// "linux-arm64", "linux-x86_64", "windows-x64" or "macos"; "" for one it
// has none for (FreeBSD, OpenBSD, another processor). os is the
// system's ("linux", "windows", "macos", "freebsd", "openbsd"), arch
// QSysInfo::currentCpuArchitecture()'s; thisSystem() this machine's.
QString systemOf(const QString &os, const QString &arch);
QString thisOs();
QString thisSystem();
// Why there is no release for that system, for Settings' row; "" where
// there is one.
QString unavailableReason(const QString &os, const QString &arch);

// The release's archive for a system ("CPS2Recomp-linux-arm64.tar.gz"), the
// SHA-256 engines.env pins for it, and where it is downloaded from: the
// project's GitHub release of the version. "" (an empty URL) for none.
QString archiveName(const QString &system);
QString sha256Of(const QString &system);
QUrl archiveUrl(const QString &system);

// Where it is installed: <data>/arcade/cps2recomp, the release's CPS2Recomp
// folder (Linux, Windows), or the folder "CPS-2 Recomp.app" is in (macOS),
// portable.txt and the user folder at its top either way.
QString installFolder(const QString &dataRoot);
// The folder the programs are in: the installed folder, or on macOS the
// app's Contents/MacOS.
QString programsFolder(const QString &installFolder, const QString &system);
// A game's program by its id ("sfa2"; "sfa2.exe" on Windows), and the
// project's launcher, which says the release is there (OSD/OS never starts
// it).
QString programPath(const QString &installFolder, const QString &system, const QString &id);
QString launcherPath(const QString &installFolder, const QString &system);
// The launcher's path from the archive's top, at the top or a folder down:
// what ProgramInstaller looks for in it.
QString archiveProgram(const QString &system);
// The version installed, as its SOURCE.txt names its source's tag
// (".../tree/v2.1.0"); "" where it doesn't say.
QString installedVersion(const QString &installFolder, const QString &system);

// What a game's program is started with beside the pads' variables, as
// "NAME=value": on a Linux console with no display server, the SDL with
// KMS/DRM that OSD/OS brings in its place (its programs carry an SDL
// without it); nothing elsewhere, where their own SDL draws as it is. The
// one place OSD/OS's SDL helper is called.
QStringList consoleEnvironment();
// Why a program said it stopped, from its output: its last line of
// "<game's name>: why" (how it says it couldn't start: a set's file
// missing, the ROM not found), else its last line but ALSA's own; "" for
// none.
QString lastError(const QString &output, const QString &gameName);

// --- The sets it plays (modules/arcade/recomp-sets.json, made by
// scripts/make-recomp-sets.py from the release's game.cfg files) ---

// A file a program reads, as game.cfg names it, with its CRC-32.
struct File {
    QString name;
    quint32 crc = 0;
};
// A set a game's program plays: its own (the set it is translated from),
// or another region's that also plays (game.cfg's other_set), whose
// program and key it reads in place of the set's own.
struct Variant {
    QString set;
    QString name;
    QList<File> program;
    QList<File> key;   // none on a CPS-1
};
struct Game {
    QString id;        // its program's name: "sfa2"
    QString name;      // "Street Fighter Alpha 2"
    QString parent;    // the set looked for beside it: "sfa2"
    Variant own;       // "sfa2u"
    QList<Variant> others;
    QList<File> graphics, soundProgram, samples;
    bool cps1 = false;
    int players = 2;
    QStringList buttons;
    QStringList display;   // its display features: "widescreen"
    // The picture and rate its program runs at: the board's 384 x 224 at
    // 59.637405 Hz.
    int width = 384;
    int height = 224;
    double refresh = 0;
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
// looks for its files (cps2recomp's machine/romset.cpp, LoadRomSet()) ---

// Where a set's files are looked for: the set's own zip, 7z or folder
// (setPath), then the zips and 7zs named after the game's set, its parent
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
    // The places as they were (stampsOf()).
    QHash<QString, QString> stamps;
};
// Whether the program plays set (one of the game's) from setPath: every
// file it reads there with the CRC-32 it is made from, nothing inflated (a
// zip's and a 7z's table, a folder's files read for their CRC-32). In an
// archive a file is found by its CRC-32 whatever its name, in a folder by
// its name. The program and its key are the set's own, else another
// region's whose files are all there (the set named first), as the program
// takes them; the graphics, sound program and samples every region's.
Verdict checkSet(const Game &game, const QString &set, const QString &setPath);

} // namespace recomp
