#pragma once
#include "Recomp.h"
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <optional>

// The recomp engines' games played together, as their own programs play
// them: online through each project's own service (recomp::Project::online),
// whose lobby lists the matches hosted there for anyone to join, a match
// joined by its code; and on the local network straight between two
// programs, a game hosted at the project's port (recomp::Project::lanPort)
// with no service at all. What is here is what a lobby says and what the
// programs are started with, with nothing of a process or the network, so
// tests/recomp_test.cpp drives it.
namespace recompnet {

// --- A project's lobby ---

// A match its lobby lists (GET <service>/v1/lobby?protocol=N): its game, by
// the id of the program that plays it ("sfa2"), its title and version as
// its host's program said them, its code (kCodeLength of the service's
// letters, which joins it), its host's name, how long it has waited, in
// seconds, and whether it is under way with viewers let in (a host of
// CPS-2 Recomp's with --net-spectators: such a match is listed while it is
// played, every other only while it has room for a player).
struct Match {
    QString game;
    QString title;
    QString version;
    QString code;
    QString name;
    int waiting = 0;
    bool watching = false;
};
// The lobby of a service, asked for the matches of a protocol: the one the
// project's release speaks (recomp::Project::onlineProtocol), which the
// service lists matches by. An empty URL for a service or a protocol that
// isn't one.
QUrl lobbyUrl(const QString &service, int protocol);
// The matches of the lobby's answer, taken as anyone could have written
// them: one without a game's id or a code that is one is left out, its
// texts made printable and cut short (kMostText), at most kMostMatches in
// the order they came (the lobby's newest first). Empty, with why, for an
// answer that isn't the lobby's.
constexpr int kMostMatches = 200;
constexpr int kMostText = 64;
QList<Match> readLobby(const QByteArray &json, QString *error = nullptr);
// A code as the services make them: six of 23456789ABCDEFGHJKMNPQRSTUVWXYZ,
// and as the programs show it, in two halves ("K7Q-M2X").
constexpr int kCodeLength = 6;
bool isCode(const QString &code);
QString spacedCode(const QString &code);
// A text a lobby carries, with no control characters, its spaces' runs
// one, at most most characters.
QString printable(const QString &text, int most);

// --- What the programs are started with ---

// How a game is played over the network, as its program is told.
enum class Way {
    Host,       // hosted through the service, in its lobby
    Unlisted,   // hosted through the service, joined only by its code
    Join,       // a match of the lobby's joined by its code
    Watch,      // a match of the lobby's watched by its code
    LanHost,    // hosted on the local network, without the service
    LanJoin,    // joined there at its host's address
    LanWatch,   // watched there
};
// Whether a project can host a match only those given its code join (a host
// out of its lobby: recomp::Project::onlineUnlisted), watch a match
// (onlineWatch, lanWatch), play online at all (a service, a protocol and the
// arguments to host and join) and on the local network (a port and the
// arguments to host and join there).
bool playsOnline(const recomp::Project &project);
bool playsOnLan(const recomp::Project &project);
bool canWatch(const recomp::Project &project, bool lan);
// What a game's program is given, after its set and its own options, to
// play it so: the project's row's words for it (recomp::Project), each
// "{port}", "{address}" and "{code}" the game's, with the name the others
// see where it has one (onlineName: "{name}"), viewers let in where the
// project lets them in by default (onlineSpectators, a host's), and, in a
// game of more than two players (gamePlayers, its list's), the people
// playing at this machine (people: "{people}", 1 or 2, as many as it has
// controllers). Nothing for a way the project has no words for.
struct Play {
    Way way = Way::Host;
    QString code;       // Join, Watch
    QString address;    // LanJoin, LanWatch: the host's
    int port = 0;       // the LAN's: the project's port where 0
    QString name;       // "" for none
    int gamePlayers = 2;
    int controllers = 1;
};
QStringList arguments(const recomp::Project &project, const Play &play);
// The people at this machine as the programs take them in a game of more
// than two (CPS-2 Recomp's tag team's four): its controllers, one or two;
// 0, nothing said, in a game of two.
int peopleFor(int gamePlayers, int controllers);
// A row's words with each "{key}" the value given.
QStringList filled(const QStringList &words, const QList<std::pair<QString, QString>> &values);

} // namespace recompnet
