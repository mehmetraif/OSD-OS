#pragma once
#include <QElapsedTimer>
#include <QObject>
#include <QVariant>
#include <QTimer>
#include <QThread>
#include <QHash>
#include <cstdint>
#include <memory>
#include <vector>
#include "../../util/PositionHistory.h"

class NfcDriver;
class AppCore;

// Runs all reader I/O on a dedicated thread. On macOS, SCardConnect can block
// inside the ctkpcscd daemon for a minute or more (sometimes forever) after
// reader replugs or rapid card swaps; polling from the main thread would
// freeze the whole UI with it. Serial reads are bounded, but they share the
// thread (and the backend's stall watchdog) for the same reason.
//
// Owns one instance of each NfcDriver and hands polling to whichever one finds
// a device first, one known to read NFC cards before any other
// (NfcDriver::readsNfc()).
class NfcPollWorker : public QObject {
    Q_OBJECT
    friend class NfcCardsTest;
public:
    NfcPollWorker();
    explicit NfcPollWorker(std::vector<std::unique_ptr<NfcDriver>> drivers);
    ~NfcPollWorker() override;

public slots:
    void start();

signals:
    // problem: with no reader, what a driver found in the way of one (a reader
    // the user has no permission on, NfcDriver::problem()), as the last
    // detection said; empty otherwise.
    void sampled(bool readerConnected, const QString &uid, const QString &deviceName, const QString &problem);

private:
    void poll();
    void detect();

    std::vector<std::unique_ptr<NfcDriver>> m_drivers;
    NfcDriver *m_active = nullptr;
    QString m_problem;
    // Detection opens device nodes, so it runs on its own slower cadence than
    // the 500 ms poll tick rather than on every miss.
    QElapsedTimer m_sinceDetect;
};

class NfcReaderBackend : public QObject {
    Q_OBJECT
    friend class NfcCardsTest;
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(bool pcscAvailable READ pcscAvailable CONSTANT)
    Q_PROPERTY(bool readerConnected READ readerConnected NOTIFY readerConnectedChanged)
    Q_PROPERTY(QString readerName READ readerName NOTIFY readerConnectedChanged)
    Q_PROPERTY(QString readerProblem READ readerProblem NOTIFY readerConnectedChanged)
    Q_PROPERTY(QString cardState READ cardState NOTIFY cardStateChanged)
    Q_PROPERTY(QString cardUid READ cardUid NOTIFY cardStateChanged)
    Q_PROPERTY(QString videoTitle READ videoTitle NOTIFY cardStateChanged)
public:
    // appCore is used only to check whether a card's target module is enabled
    // before handing off to it; may be null in tests.
    explicit NfcReaderBackend(const QString &appRoot, const QString &dataRoot,
                              AppCore *appCore = nullptr, QObject *parent = nullptr);
    ~NfcReaderBackend() override;

    Q_INVOKABLE void reloadMapping();
    Q_INVOKABLE void resetAfterPlayback();

    // The module's Root.qml raises/lowers this on load/unload. The configured
    // enabled setting owns polling lifetime; active view state only decides
    // whether card events may change state or request playback.
    Q_INVOKABLE void setModuleActive(bool active);

    // Card-write capture. While armed, the next tapped card is reported via
    // cardCaptured instead of being played, and it works from anywhere in the app
    // (unlike ordinary taps, which are gated on the NFC module being on screen).
    // Arming is always a deliberate user action — never a passive listen — so a
    // card set down near the reader while browsing can't trigger a write.
    Q_INVOKABLE void setCardCapture(bool armed);
    // Existing mapping title for a UID, or empty when the card is unmapped. Lets
    // the writer confirm before replacing a card that already plays something.
    Q_INVOKABLE QString mappedTitleForUid(const QString &uid) const;
    // Writes (or replaces) a card's tag file. title becomes the filename and the
    // display name; ref is the line-2 playback ref; mode is the optional line-3
    // token, omitted when empty. Returns false and warns on failure.
    Q_INVOKABLE bool writeCardFile(const QString &uid, const QString &title,
                                   const QString &ref, const QString &mode);

    Q_INVOKABLE QVariantMap getSavedPosition(const QString &videoPath);
    Q_INVOKABLE void        savePosition(const QString &videoPath, int positionMs, int playlistPos);
    Q_INVOKABLE void        clearPosition(const QString &videoPath);
    Q_INVOKABLE void        get_resume_playback_options();
    Q_INVOKABLE void        get_auto_subtitles_options();
    Q_INVOKABLE void        get_subtitle_languages();
    // Auto Show Subtitles as saved (appCore.get_setting()), as the choice it
    // is: "forced", "on" or "off", one saved in the old On/Off form too.
    Q_INVOKABLE QString     autoSubtitlesChoice(const QVariant &saved) const;
    Q_INVOKABLE QString     ytdlFormatForResolution(const QString &resolution) const;

    // True when at least one reader driver is compiled in. The PN532 serial
    // driver links nothing, so this is really "is this a platform we support"
    // (Linux, macOS and the BSDs) — unlike pcscAvailable(), which depends on
    // libpcsclite being found.
    bool available() const {
#if defined(Q_OS_LINUX) || defined(Q_OS_BSD4)
        return true;
#else
        return false;
#endif
    }
    // Lets the UI tell "no reader plugged in" apart from "this build has no
    // PC/SC support, so only a PN532 will work".
    bool pcscAvailable() const;
    bool readerConnected() const { return m_readerConnected; }
    // e.g. "ACS ACR122U PICC Interface" or "PN532 v1.6 (/dev/ttyUSB0)".
    QString readerName() const { return m_readerName; }
    // With no reader connected, what stands in the way of one the user can
    // fix: "No access to /dev/ttyUSB0: run scripts/setup-nfc-reader.sh" for a
    // PN532 the user has no permission on. Empty otherwise.
    QString readerProblem() const { return m_readerProblem; }
    // "none" (no card / idle), "unmatched" (card with no tag file or no path yet), "matched" (playing)
    QString cardState() const { return m_cardState; }
    QString cardUid() const { return m_cardUid; }
    QString videoTitle() const { return m_videoTitle; }

signals:
    void readerConnectedChanged();
    void cardStateChanged();
    void playbackRequested(const QString &videoPath);
    // A tapped card whose ref belongs to another module (e.g. a Plex guid). The
    // receiving view routes to moduleId's entry point; ref and mode are passed
    // through untouched. Kept separate from playbackRequested so the file/stream
    // playback path is unaffected.
    void cardHandoffRequested(const QString &moduleId, const QString &ref, const QString &mode);
    // A card tapped while capture was armed. existingTitle is non-empty when the
    // card already maps to something, so the writer can confirm before replacing.
    void cardCaptured(const QString &uid, const QString &existingTitle);
    void dynamicOptionsReady(const QString &key, const QVariant &options);

public slots:
    void onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);

private slots:
    void onSampled(bool readerConnected, const QString &uid, const QString &deviceName, const QString &problem);

private:
    struct MappingEntry {
        QString path;  // empty = known card with a tag file but no path yet
        QString title;
        QString mode;  // optional line-3 token ("shuffle"), empty when absent
        QString file;  // the tag file's own name, its extension as it is (Dune.TXT)
    };

    AppCore *m_appCore = nullptr;
    QString m_appRoot;
    QString m_dataRoot;
    QString m_tagsDir;
    QHash<QString, MappingEntry> m_mapping;
    bool m_pollingEnabled = false;
    QThread *m_workerThread = nullptr;
    NfcPollWorker *m_worker = nullptr;
    QTimer *m_watchdog = nullptr;
    qint64 m_lastSampleMs = 0;
    int m_respawnCount = 0;
    bool m_readerConnected = false;
    QString m_readerName;
    QString m_readerProblem;
    QString m_cardState = "none";
    QString m_cardUid;
    QString m_videoTitle;
    // The card on the reader, kept until it is lifted: missed by that many
    // samples in a row (kLiftedSamples), as a reader misses one now and then
    // with the card still on it.
    QString m_lastUid;
    int m_missedSamples = 0;
    bool m_playbackActive = false;
    bool m_moduleActive = false;
    bool m_captureArmed = false;

    // Where each mapped video was stopped (nfc_reader_history.json), the most
    // recently played kept.
    PositionHistory m_history;

    QString tagsDirPath() const;
    void setTagsDir(const QString &path);
    void scanTagsDir();
    void loadTagsDir();  // mkpath + scanTagsDir
    bool m_tagsRead = false;  // m_mapping is the tags folder's, read since it was set
    bool parseTagFile(const QString &filePath, QString &uidOut, QString &pathOut,
                      QString &modeOut) const;
    void writeStubFile(const QString &normalizedUid);
    void setPollingEnabled(bool enabled);
    void startPolling();
    void stopPolling();
    void setReaderConnected(bool connected, const QString &name, const QString &problem = {});
    void startWorker();
    void abandonWorker(int waitMs);
    void setCardState(const QString &state, const QString &uid = {}, const QString &title = {});
    QString normalizeUid(const QString &uid) const;
    QString resolveVideoPath(const QString &path) const;
};
