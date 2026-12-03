#pragma once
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

} // namespace recomp
