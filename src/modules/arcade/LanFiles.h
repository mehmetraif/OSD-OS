#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>
#include <memory>
#include <optional>

class QNetworkAccessManager;
class QTcpServer;
class QTcpSocket;

// LAN Play's games handed on: a game hosted on the local network whose files
// a machine joining it hasn't, which the host's OSD/OS sends it. While a game
// is hosted there, a small server of OSD/OS's own (LanFileServer) says which
// game it is and which archives it plays from, and sends those, and nothing
// else, over plain HTTP at the claim port's number (libretro::kLanClaimPort),
// TCP; the machine joining asks and downloads (LanFetch). Which of a host's
// archives it takes is its own list's say, never the host's
// (ArcadeBackend::lanGameSets()), and what is in them is gone over before
// they go in the folder (wrongIn()).
namespace lanfiles {

struct File {
    QString name;       // "mslug.zip", as it goes in the games folder
    qint64 size = 0;
    QString path;       // where it is: the host's own, never sent
};
struct Game {
    QString set;        // the set hosted, in lower case, as its room says it
    QString title;
    QList<File> files;  // its own archive, then those it takes files from
};
qint64 bytesOf(const QList<File> &files);

// More than any game that plays over the network has: what a host says beyond
// them isn't one.
constexpr int kMostFiles = 32;
constexpr qint64 kMostFileBytes = qint64(4) * 1024 * 1024 * 1024 - 1;
constexpr int kMostSaid = 64 * 1024;

// An archive's name that can go in the games folder: a set's, or a TAD reComp
// mod's, with .zip or .7z; no path, nothing hidden, no spaces.
bool isArchiveName(const QString &name);
// The set an archive's name is of, in lower case: "mslug" for "MSLUG.zip".
QString setOf(const QString &name);
// The host's file at path, as name; one of no size for one that isn't there.
File fileAt(const QString &path, const QString &name);

// What a set's archive is to hold, as this machine's own list says: each
// ROM's name, in lower case, to the CRC-32s it may have. A name the list
// knows no CRC-32 of has none there.
using Roms = QHash<QString, QSet<quint32>>;
// Why the archive at path, a set's, isn't to go in the games folder: it isn't
// whole, or a ROM of the set's in it has other contents than the set's; "" for
// one that may. A file the list doesn't know, by its name or by its CRC-32,
// is none of the set's, and one in a folder of the archive another version's
// (a merged set's): neither is held against it, nor is a ROM it lacks, which
// the game's own check says. Reads the whole archive: not for the app's
// thread.
QString wrongIn(const QString &path, const Roms &roms);

// What a host says of its game (JSON), and that read back: its title made
// printable; nothing for an answer that isn't one, or that names a file that
// can't be.
QByteArray describe(const Game &game);
std::optional<Game> read(const QByteArray &data);

// Where a host at address says it, and has one of its files.
QUrl gameUrl(const QString &address, quint16 port);
QUrl fileUrl(const QString &address, quint16 port, const QString &name);

} // namespace lanfiles

// The host's side. It answers machines of the local network alone
// (libretro::isLanSender()), a few at a time, a GET of the game or of one of
// its files (or of the rest of one, for a download cut short), each on a
// connection of its own, read from the disk as it is sent. What it sends
// yields to the game's own traffic: it is marked as background traffic (DSCP
// CS1), which Wi-Fi sends after everything else.
class LanFileServer : public QObject {
    Q_OBJECT
public:
    explicit LanFileServer(QObject *parent = nullptr);

    // game served at port until stop() (the game ends), in place of any
    // before it. False where the port can't be had: the game is hosted all
    // the same, for those who have it.
    bool start(const lanfiles::Game &game, quint16 port);
    // The downloads under way cut short, to go on another time.
    void stop();
    // The port it answers at, 0 while it doesn't.
    quint16 port() const;

    // A connection nothing goes over is given up on after so long, and so
    // many are answered at once.
    static constexpr int kIdleMs = 20000;
    static constexpr int kMostClients = 8;

private:
    void take(QTcpSocket *socket);

    QTcpServer *m_server = nullptr;
    std::shared_ptr<const lanfiles::Game> m_game;
    int m_clients = 0;
};

// The joining side: what a host says of its game, and its files downloaded.
class LanFetch : public QObject {
    Q_OBJECT
public:
    explicit LanFetch(QObject *parent = nullptr);
    ~LanFetch() override;

    // The host at address asked what it hosts, unless it is being asked:
    // answered(), with nothing for one that doesn't say (no OSD/OS there, an
    // older one, Share Games off).
    void ask(const QString &address, quint16 port);

    // files downloaded from the host at address into folder, one after
    // another, each as <name>.part until it is whole, found to be its set's
    // (lanfiles::wrongIn(), by what romsOf says the set is to hold, asked off
    // the app's thread) and on the disk; one already there is left as it is.
    // progressChanged() as they come, then finished(), with why not where one
    // couldn't be had. A download cut short goes on from where it was the
    // next time (util/PartialDownload.h).
    using RomsOf = std::function<lanfiles::Roms(const QString &set)>;
    void start(const QString &address, quint16 port, const QList<lanfiles::File> &files, const QString &folder,
               const RomsOf &romsOf = {});
    // Given up on: nothing more is said of it.
    void stop();
    bool active() const { return m_run != nullptr; }
    // Of all the files.
    qint64 received() const;
    qint64 total() const;

signals:
    void answered(const QString &address, const std::optional<lanfiles::Game> &game);
    void progressChanged();
    void finished(const QString &error);

private:
    struct Run;
    void next();
    void end(const QString &error);

    QNetworkAccessManager *m_asks;
    QSet<QString> m_asking;      // the hosts being asked
    QNetworkAccessManager *m_downloads;
    std::shared_ptr<Run> m_run;  // the download under way
};
