#pragma once
#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QUrl>
#include <functional>
#include <memory>

class QNetworkAccessManager;
class QNetworkReply;
namespace background {
class Pace;
}
namespace recomp {
struct Project;
}

// What Settings → Arcade's downloads share (FbneoInstaller, ProgramInstaller):
// one at a time (running()), its progress from 0 to 100, and finished() once
// it is over. The last of the work, off the GUI thread, gives m_watcher ""
// once all of it is in place, else why not, and after "" what the user
// should know of it, where there is something; one that fails is logged, and
// what it brought goes (removeParts()), but for the part of a file the next
// download can go on with (util/PartialDownload.h). What was installed stays
// as it was.
class Installer : public QObject {
    Q_OBJECT
public:
    bool running() const { return m_running; }
    int  progress() const { return m_progress; }   // 0 to 100

signals:
    void progressChanged();
    // ok: in place, message what the user should know of it ("" nothing:
    // ProgramInstaller's what of the user's could not be carried into it);
    // else message says why not.
    void finished(bool ok, const QString &message);

protected:
    explicit Installer(QObject *parent);
    // Under way, from 0.
    void begin();
    void setProgress(int progress);
    void fail(const QString &message);
    // No longer under way, with nothing said of it (cancel()).
    void stopped();

    QNetworkAccessManager *const m_nam;
    QFutureWatcher<QString> *const m_watcher;

private:
    // What is downloaded, for the log: "FinalBurn Neo", "RetroArch".
    virtual QString what() const = 0;
    virtual void removeParts() = 0;

    int  m_progress = 0;
    bool m_running = false;
};

// A program no package manager brings, downloaded as an archive and
// unpacked into <data>/arcade: on Windows RetroArch (Settings → Arcade →
// FinalBurn Neo), from libretro's build server, and MAME (Settings → Arcade
// → MAME), from mamedev's releases on GitHub, a self-extracting archive, each
// the version every OSD/OS machine plays with (scripts/engines.env): the
// OSD/OS image's, Debian trixie's, so that a PC plays with a Pi on the same
// programs: the same sets, and the same RetroArch over the network. And on
// every system its releases are for, each recomp engine (Settings → Arcade →
// CPS-2 Recomp, SF3comp, Spelunkomp), from its project's release that
// engines.env pins, a .tar.gz
// for Linux and a zip for Windows and macOS. The archive is downloaded as a
// .part file and unpacked beside it (SevenZip, TarGz or ZipFiles, by its
// name's ending), and the folder the program came out in is moved into place
// once it is whole, over one downloaded before, what of the folder before is
// the user's (Source::keep) carried into it. Nothing is in place before all
// of it is. The archive is checked against its SHA-256 (scripts/engines.env)
// before any of it is unpacked, where one is known.
class ProgramInstaller : public Installer {
    Q_OBJECT
public:
    struct Source {
        QString name;              // "RetroArch", "MAME": for the messages
        QString version;           // the one downloaded: "1.20.0", "0.276"
        bool    available = false; // built for this machine: 64-bit Windows
        QUrl    archive;           // the archive, a 7z or a self-extracting one
        // Its SHA-256 in hexadecimal, which the download must have before
        // anything of it is unpacked; "" when none is known (not checked,
        // and logged).
        QString sha256;
        // What the archive must hold, at its top or one folder down: a
        // file's name, or a path to it ("CPS-2 Recomp.app/Contents/MacOS/
        // cps2recomp-launcher"). The folder it is under is what goes into
        // place (the archive's top for one at its top).
        QString program;
        // The folder it ends up as: <data>/arcade/retroarch/RetroArch-Win64.
        QString target;
        // What of the folder before, by name at its top, is carried into
        // the new one rather than going with it, where the new one hasn't
        // its own: the user's things kept there (a recomp engine's user
        // folder and portable.txt). None for RetroArch and MAME, whose folder
        // is replaced whole.
        QStringList keep;
        // Empty files made at the new folder's top where there are none: a
        // recomp engine's portable.txt, which keeps its settings and saves
        // in that folder.
        QStringList touch;
        // The most the archive may be (0: 512 MB), and what comes out of it
        // (0: 3 GB).
        qint64 archiveMaxBytes = 0;
        qint64 unpackedMaxBytes = 0;
        // Its programs, each a game's of tens of megabytes, all but
        // `program`, are kept packed where the disk is short
        // (recomp::packedPath()): a .tar.gz's alone.
        bool packs = false;
        // How many times its archive's bytes the disk must have free as the
        // download starts, the version before staying till the new one is
        // whole: the archive, and what comes out of it where some of that
        // is known (a recomp engine's).
        double room = 1.0;
        // A raise nobody asked for (an OSD/OS update's): it rests between
        // the pieces it writes, and waits while a video or a game has the
        // screen (setScreenTaken()).
        bool unasked = false;
    };
    // How the last download failed: the server never answered (no network);
    // it did, and the download was cut short or refused; or in a way that
    // another try won't change by itself (no room on the disk, a file not
    // the one expected, one that couldn't be unpacked or put in place).
    enum class Failure { Unreached, CutShort, Lasting };
    Failure failure() const { return m_failure; }
    // The bytes free for the user on the disk a folder is on; a test's.
    static std::function<qint64(const QString &folder)> freeSpace;
    // The disk is short with less than this free: a game's program is then
    // kept packed. A Raspberry Pi's system has 8 GiB in all, with some 3 GB
    // for the engines, whose programs take 1 to 3 GB each unpacked.
    static constexpr qint64 kRoomyBytes = qint64(8) * 1000 * 1000 * 1000;
    // libretro's RetroArch and mamedev's MAME, for a 64-bit Windows.
    static Source retroarch(const QString &dataRoot);
    static Source mame(const QString &dataRoot);
    // A recomp engine's release for a system (recomp::systemOf():
    // "linux-arm64", "linux-x86_64", "windows-x64", "macos"; "" for one it
    // has none for, which isn't available, nor is one engines.env pins no
    // SHA-256 for), into <data>/arcade/<its id> (CPS-2 Recomp's:
    // <data>/arcade/cps2recomp).
    static Source recomp(const recomp::Project &project, const QString &dataRoot, const QString &system);
    // The name of the 64-bit Windows build in mamedev's release of a
    // version: mame0276b_64bit.exe up to 0.280, mame0281b_x64.exe from 0.281.
    static QString mameWindowsFile(const QString &version);
    // What a download stopped by the app closing or a power cut left beside
    // target (its archive and the folder it was being unpacked in, hundreds
    // of megabytes): removed while none of it downloads, as the app starts.
    // The part of an archive the next download can go on with stays, of the
    // one at `keep` alone.
    static void removeLeftovers(const QString &target, const QUrl &keep = QUrl());

    explicit ProgramInstaller(QObject *parent = nullptr);
    ~ProgramInstaller() override;

    // Downloads and unpacks it, going on with an archive a download before
    // was cut short of; finished() follows. One cut short leaves the version
    // that was there.
    void start(const Source &source);
    // Stops a download nobody wants any more: what came of its archive goes,
    // and finished(false, "") follows at once. False for none under way, or
    // one whose archive is all there: it is unpacked to its end.
    bool cancel();
    // The version in place stays while one of its games plays: a download
    // comes in and unpacks beside it all the same, and goes into place once
    // release() is called. False where it is going into place at this very
    // moment: the game is not to start.
    bool hold();
    void release();
    // A video or a game has the screen, or no longer does: a download nobody
    // asked for stops where it is and goes on after it, what was unpacked
    // and the part of its archive kept meanwhile; one asked for goes on,
    // resting between the pieces it writes.
    void setScreenTaken(bool taken);
    // Whether the one under way waits for the screen so.
    bool paused() const { return running() && m_source.unasked && m_screenTaken; }

private:
    // Asked by the thread that unpacks, as it is about to go into place.
    struct Place;
    void fetchArchive(const QUrl &url);
    QNetworkReply *fetching() const;    // the archive's request, while it is under way
    void keepPace();
    void unpack();
    QString what() const override { return m_source.name; }
    // Hundreds of megabytes on the disk, but for what the next download can
    // go on with.
    void removeParts() override;
    // The archive as it downloads, and the folder it is unpacked in, both
    // beside the folder it ends up as: <target>.7z.part (.tar.gz.part,
    // .zip.part for those) and <target>.part.
    QString archivePart() const;
    QString unpackFolder() const;

    Source m_source;
    Failure m_failure = Failure::Unreached;
    const std::shared_ptr<Place> m_place;
    const std::shared_ptr<background::Pace> m_pace;
    bool m_screenTaken = false;
    bool m_fetchLater = false;          // the archive's download, once the screen is free
};
