#pragma once
#include <QObject>
#include <QString>
#include <QVariant>
#include "TmdbCatalog.h"

class AppCore;
class CageKeys;
class DisplayHandoff;
class WidevineCdm;
class QTimer;
class ScriptLauncher;

// A streaming service opened as its own web player, full screen: Netflix and
// Prime Video, one instance each. Neither has an API a front end like this one
// could browse with, and their streams are Widevine-protected, so mpv can't
// play them; Chromium with Widevine can. scripts/web-player.sh works out how
// to run the browser on each target, under the cage kiosk compositor on a
// headless Pi, and this runs it as a takeover through its own ScriptLauncher,
// the way the Scripts module runs a takeover script: on a headless Pi
// DisplayHandoff brackets the run, and the screen comes back once the browser
// and everything it started have exited. Its catalog (TmdbCatalog) is what the
// module browses before it opens a title.
//
// The browser keeps a profile of its own per service, and the service's
// sign-in lives there: SIGN IN in the module's settings opens signInUrl in it,
// and signOut() deletes it. YouTube's sign-in is one of these too, with no
// catalogue, owned by YouTubeBackend, whose yt-dlp reads the sign-in from it.
class WebPlayerBackend : public QObject {
    Q_OBJECT
    // Not done with the screen yet: the browser is open, or it has closed and
    // the processes it left behind are still exiting.
    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    // Null for a service with no catalogue (YouTube's sign-in).
    Q_PROPERTY(QObject *catalog READ catalog CONSTANT)
    Q_PROPERTY(QString signInUrl READ signInUrl CONSTANT)
    // The player has been opened since the app started: the way back has been
    // shown once, and later titles open without stopping to show it again.
    Q_PROPERTY(bool opened READ opened NOTIFY openedChanged)
    // How much of what the service plays with has been downloaded (prepare()),
    // 0 to 100.
    Q_PROPERTY(int prepareProgress READ prepareProgress NOTIFY prepareProgressChanged)

public:
    struct Service {
        QString id;         // the short name the run and the browser profile go by ("netflix")
        QString homeUrl;    // the page the service opens at
        QString signInUrl;  // the page SIGN IN opens at
        // No providerName: a service with nothing to browse, so no catalogue.
        TmdbCatalog::Service catalog;
        // Its sign-in is read back from the browser's profile (YouTube's, by
        // yt-dlp), so Safari, which keeps none, won't do: on a Mac it needs
        // Google Chrome or Chromium.
        bool needsChromium = false;
        // It plays with Google's Widevine, which a PC's Chromium comes
        // without (WidevineCdm.h).
        bool needsWidevine = false;
    };

    // The module's settings, and the app's Scaling, are read through appCore;
    // without one, there are none.
    explicit WebPlayerBackend(const Service &service,
                              const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                              DisplayHandoff *handoff, QObject *parent = nullptr);

    bool running() const;
    QObject *catalog() const { return m_catalog; }
    QString signInUrl() const { return m_signInUrl; }
    bool opened() const { return m_opened; }
    int prepareProgress() const { return m_prepareProgress; }

    // Where web-player.sh keeps the browser's profile for this service, and so
    // its sign-in: <data>/<service>/browser, but on OpenBSD
    // ~/.config/chromium/osdos-<service>, as its Chromium can open nothing of
    // the home folder outside its own folders (unveil(2)).
    QString browserProfile() const;

    // The browser web-player.sh opens a service in, looked for as the script
    // looks (keep the two in step): the first of chromium, chromium-browser,
    // google-chrome-stable, google-chrome and chrome (the BSDs' Chromium) on
    // the PATH, then on Linux Flathub's Google Chrome, then its Chromium
    // (SteamOS's, from Discover, which put no command on the PATH), each the
    // user's installation before the system's (util/Flatpak.h); on a Mac
    // Google Chrome's app, then Chromium's, in /Applications or
    // ~/Applications. What is run: the command, the Flatpak's launcher or the
    // app's own program; "" where there is none (always on Windows, which
    // can't run the script), and a Mac plays in Safari.
    static QString browserProgram();

    // Before launch(): true where the browser has all the service plays with.
    // False while Widevine is downloaded for it, the first time one of these
    // services opens on a PC whose Chromium comes without, and again once
    // this app brings a newer one; prepared() follows, unless cancelPrepare()
    // gives up on it.
    Q_INVOKABLE bool prepare();
    Q_INVOKABLE void cancelPrepare();

    // Opens the service at url, or at its home page. Returns false, with
    // lastError() saying why, when nothing was started: no browser, or no
    // kiosk compositor on a headless Pi. Those are checked before the screen is
    // handed over, so a missing package never blanks the screen. keyboardColors
    // are the browser's on-screen keyboard's (scripts/web-keyboard.js), the
    // letters' and the ground's: "#ffffff #0000aa".
    Q_INVOKABLE bool launch(const QString &url = QString(), const QString &keyboardColors = QString());
    // A press of what an action (controllers::actionName()) is in a page, for
    // the browser: a pad's button, which it doesn't read itself, or a key bound
    // in Settings → Controls. Without a desktop only (CageKeys.h).
    Q_INVOKABLE void typeAction(const QString &action);
    Q_INVOKABLE QString lastError() const { return m_lastError; }

    // The last lines the launcher printed: the only diagnostic a user gets
    // when the browser exits at once on a headless Pi.
    Q_INVOKABLE QString output() const;

    // Closes the browser and everything it started: the way back without a
    // keyboard to close it with. As Ctrl+W closes it where web-player.sh
    // --close can (under cage, or a Mac's Chrome, asked to quit), so it saves
    // a fresh sign-in first; stopped outright where it can't, or if it is
    // still open a few seconds on.
    Q_INVOKABLE void close();

    // manifest: sign_out (action). Deletes the browser profile, which is where
    // the service's sign-in lives.
    Q_INVOKABLE void signOut();

    // "authed" while the browser keeps a profile for the service, where its
    // sign-in lives (made by SIGN IN, or by a title played, which needs one),
    // "none" once there is none: SIGN OUT is dimmed then, and SIGN IN reads
    // SIGNED OUT. The browser keeps no name the app can read.
    Q_INVOKABLE QString get_auth_state() const;

    // manifest: region's options_slot. The countries whose catalogue can be
    // listed, by name, each saved as its code: dynamicOptionsReady("region",
    // [{ id: "GB", label: "UK" }, …]), the one an install that never chose
    // starts from marked `default` (defaultRegion()).
    Q_INVOKABLE void get_regions();
    // The catalogue's country where none was chosen: the time zone's
    // (Settings → System → Time Zone, systemlocale::timeZone() under
    // SYSTEM_ROOT, else the system's own) when it is one of the regions
    // offered, else US. `zone` for a given one, as the tests ask.
    static QString defaultRegion(const QString &zone = QString());

public slots:
    // The module's catalogue region and language (wired by registerModule).
    void onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);

signals:
    void runningChanged();
    void openedChanged();
    void prepareProgressChanged();
    // Widevine is there, or why not.
    void prepared(const QString &why);
    // get_auth_state() may have changed: a run of the browser has ended, or
    // signOut() deleted the profile.
    void authStateChanged();
    void dynamicOptionsReady(const QString &key, const QVariant &options);
    // Once per launch. reason: "ok" (the browser was closed), "failed",
    // "stopped" (close() had to stop it) or "failed_to_start".
    void finished(int exitCode, const QString &reason);

private:
    // The module's Scaling, or the app's when it is "Default", as
    // web-player.sh takes it: letterbox, 14:9, panscan or anamorphic.
    QString scaling() const;
    QString moduleId() const { return QStringLiteral("com.osdos.") + m_service; }
    QString script() const;
    void    applySetting(const QString &key, const QVariant &value);
    // close()'s last resort: SIGTERM, then SIGKILL, to everything the run started.
    void    stop();

    QString         m_service;
    QString         m_url;
    QString         m_signInUrl;
    bool            m_needsChromium = false;
    WidevineCdm    *m_widevine = nullptr;   // null for a service that needs none
    int             m_prepareProgress = 0;
    TmdbCatalog    *m_catalog = nullptr;
    QString         m_appRoot;
    QString         m_dataRoot;
    AppCore        *m_appCore = nullptr;
    QString         m_lastError;
    ScriptLauncher *m_launcher = nullptr;
    bool            m_opened   = false;
    CageKeys       *m_keys = nullptr;
    // Running until the run's cage is there to type into.
    QTimer         *m_attachTimer = nullptr;
    // Running from close() until the run ends: the browser's time to close.
    QTimer         *m_closeTimer = nullptr;
};
