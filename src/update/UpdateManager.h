#pragma once
#include "util/PartialDownload.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QFile>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <functional>

class QNetworkReply;

// In-app self-update: checks GitHub Releases for a newer version (by the
// website's copy of the latest release's record when GitHub's API doesn't
// answer), downloads the platform asset into DATA_ROOT/updates, and applies it.
//   - Linux (RPi): download stages the tarball; choosing Apply writes the
//     staged.sha256 marker that arms it — the launcher (/usr/local/bin/osdos,
//     written by scripts/install.sh) verifies and swaps an armed stage into
//     /opt/osdos before the next exec. Under the autostart service, "Apply &
//     Restart" exits with code 11 so systemd relaunches immediately (see
//     osdos-stop); otherwise the update applies on the next manual launch.
//   - Linux (AppImage, x86_64/SteamDeck): no launcher layer — the AppImage IS
//     the entry point. Apply checks and swaps the verified image over $APPIMAGE
//     in-process, off the app's thread (state applying; keeping a .bak), then in
//     Desktop Mode a detached helper waits for the app to quit and relaunches;
//     in Gaming Mode (gamescope/Steam) it just quits and the user relaunches
//     from Steam.
//   - macOS: spawns a detached helper script that waits for the app to quit,
//     mounts the DMG, swaps /Applications/osdos.app, and relaunches.
// A helper that can't be written or started leaves the app open on the error
// state, saying so, rather than quitting with nothing to follow it.
class UpdateManager : public QObject {
    Q_OBJECT
    // idle | checking | upToDate | updateAvailable | downloading | readyToApply | applying | error
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString currentVersion READ currentVersion CONSTANT)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY infoChanged)
    Q_PROPERTY(QString releaseNotes READ releaseNotes NOTIFY infoChanged)
    Q_PROPERTY(qreal downloadProgress READ downloadProgress NOTIFY progressChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY stateChanged)
    Q_PROPERTY(bool canApply READ canApply CONSTANT)
    Q_PROPERTY(QString applyHint READ applyHint CONSTANT)
public:
    explicit UpdateManager(const QString &appRoot, const QString &dataRoot,
                           QObject *parent = nullptr);

    QString state() const { return m_state; }
    QString currentVersion() const;
    QString latestVersion() const { return m_latestVersion; }
    QString releaseNotes() const { return m_releaseNotes; }
    qreal downloadProgress() const { return m_downloadProgress; }
    QString errorMessage() const { return m_errorMessage; }
    bool canApply() const { return m_canApply; }
    QString applyHint() const { return m_applyHint; }

    Q_INVOKABLE void checkForUpdates();
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void applyAndRestart();
    Q_INVOKABLE void discardStagedUpdate();

signals:
    void stateChanged();
    void infoChanged();
    void progressChanged();

private:
    friend class ReliabilityTest;
    // Whether release is a newer version than running (UpdateManager.cpp).
    static bool isNewer(const QString &release, const QString &running);
    // Whether a release's file is this build's, by the end of its name; none
    // is for a machine the release has nothing for (no suffix), whose every
    // name an empty end would fit.
    static bool isAsset(const QString &name, const QString &suffix) {
        return !suffix.isEmpty() && name.endsWith(suffix);
    }
    void setState(const QString &state, const QString &error = QString());
    void evaluateApplyCapability();
    void reconcileStagingDir();
    void askFeed(int index, const QString &firstError);
    // The latest release's record, GitHub's or the website's copy of it.
    void handleReleaseInfo(const QByteArray &json, bool copy = false);
    // The hex of a release asset's digest as GitHub gives it ("sha256:<64
    // hex digits>"), in lower case; "" for none or another kind.
    static QString assetDigest(const QString &digest);
    // Why an update of size bytes, `here` of them downloaded, hasn't the room
    // it takes to be put in place, with what it needs and what is free; "" when
    // it has.
    QString noRoom(const QString &asset, qint64 size, qint64 here) const;
    // The bytes free for the user on the disk a folder is on; a test's.
    static std::function<qint64(const QString &folder)> freeSpace;
    // Whether what staged.json says was downloaded is there, whole, and newer
    // than the app running.
    bool stageWhole(const QJsonObject &staged) const;
    void startAssetDownload();
    void finishDownload();
    // The whole file's SHA-256, once it has been read back: checked against
    // the release's, and the update staged.
    void finishVerification(const QString &sha256);
    void applyLinux();
    void applyAppImage();
    // The AppImage at target replaced by the one at staged, whole or not at
    // all: "" when it is, else what to tell the user (UpdateManager.cpp).
    static QString replaceAppImage(const QString &staged, const QString &target);
    // What a self-update left beside the AppImage at image, seen to as the
    // app starts: its backup swept, or put back where the image is gone.
    static void settleAppImage(const QString &image);
    void applyMacos();
    // A helper script, written to the updates folder as `name`, started apart
    // from the app with args, to do what can only be done once the app has
    // quit. False, on the error state with `failure` for the message, when it
    // couldn't be written or started: the app then stays open.
    bool launchHelper(const QString &name, const char *script, const QStringList &args,
                      const QString &failure);
    QString updatesDir() const;
    QString stagedJsonPath() const;
    QString stagedSha256Path() const;
    bool writeStagedMarkers(const QString &sha256Hex);
    QJsonObject readStaged() const;
    void clearStagingFiles();

    QNetworkAccessManager m_nam;
    QStringList m_feeds;   // the records of the latest release, in the order asked
    QString m_appRoot;
    QString m_dataRoot;

    QString m_state = "idle";
    QString m_latestVersion;
    QString m_releaseNotes;
    QString m_errorMessage;
    qreal m_downloadProgress = 0.0;
    bool m_canApply = false;
    QString m_applyHint;

    // Latest-release asset picked for this platform
    QString m_assetName;
    QString m_assetUrl;
    qint64 m_assetSize = 0;
    QString m_expectedSha256;   // the asset's digest as GitHub keeps it: none is taken without one

    QNetworkReply *m_downloadReply = nullptr;
    QFile m_downloadFile;               // the asset's .part (util/PartialDownload.h)
    qint64 m_downloadedBefore = 0;      // how much of it a download cut short had left
    partial::Answer m_downloadAnswer = partial::Answer::Other;
    // Why the download was aborted from here (a chunk that couldn't be
    // written).
    QString m_downloadError;
    bool m_downloadCancelled = false;   // by the user (cancelDownload), not by a stalled transfer
};
