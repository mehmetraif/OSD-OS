#pragma once
#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QProcess>
#include <QPointer>
#include "../util/MpvSocket.h"
#include <QSize>
#include <QTimer>
#include <QJsonArray>
#include <QStringList>
#include <QVariantMap>
#include <functional>
#include "EmbeddedMpv.h"
#include "../audio/AudioOutput.h"

class AppCore;
class DisplayHandoff;

class MpvController : public QObject {
    Q_OBJECT
    Q_PROPERTY(int position    READ position    NOTIFY positionChanged)
    Q_PROPERTY(int duration    READ duration    NOTIFY durationChanged)
    Q_PROPERTY(int playlistPos READ playlistPos NOTIFY playlistPosChanged)
    // Transparent Background (see below): a session is playing inside the
    // app's own window, and VideoSurface shows its picture...
    Q_PROPERTY(bool videoActive READ videoActive NOTIFY videoActiveChanged)
    // ...and goes on behind the menus, back having returned to them.
    Q_PROPERTY(bool background READ background NOTIFY backgroundChanged)
    // What its player noted of the session behind the menus (noteSession), so
    // the main menu can offer it back; empty while there is none.
    Q_PROPERTY(QVariantMap backgroundNote READ backgroundNote NOTIFY backgroundChanged)
    // A session its player left with its menu's Browse while an mpv process
    // had the screen (leaveSession), for the main menu to offer back as it
    // does one behind the menus; empty while there is none.
    Q_PROPERTY(QVariantMap leftNote READ leftNote NOTIFY leftNoteChanged)
    // Why the last session ended "failed", in a few words for its player to
    // show (Components/PlaybackNotice.qml): "mpv is not installed", "mpv
    // could not be started", "Another program has the screen", "mpv could
    // not play it". Empty again as the next session is asked for.
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    // And what there is to add, as it is written: how to install mpv on this
    // system, the system's word on why it couldn't start, the screen's
    // holder, or mpv's own line on the video ("[ffmpeg] https: HTTP error
    // 404 Not Found"). Empty where there is none.
    Q_PROPERTY(QString lastErrorDetail READ lastErrorDetail NOTIFY lastErrorChanged)
    // That failure was the player's own, not the video's: nothing a transcode
    // or another stream would mend, so a player doesn't fall back to one.
    Q_PROPERTY(bool playerFailed READ playerFailed NOTIFY lastErrorChanged)

public:
    explicit MpvController(const QString &appRoot, const QString &dataRoot,
                           AppCore *appCore = nullptr,
                           DisplayHandoff *handoff = nullptr,
                           QObject *parent = nullptr);
    ~MpvController() override;
    // How long a session's mpv, started with `args` to play `media`, has to
    // open it (opened false) or, opened, to show its first picture
    // (watchStart()). Public for its test.
    static int startTimeoutMs(const QStringList &media, const QStringList &args, bool opened);

    int position()    const { return m_position;    }
    int duration()    const { return m_duration;    }
    int playlistPos() const { return m_playlistPos; }

    // Plays a video: one request with named fields, each left out at its
    // default (PlaybackRequest's below). `url` is what plays; `startSeconds`
    // where; `audioTrack` mpv's --aid, 0 or less its own choice; `subTrack`
    // -2 none, -1 forced only (the default), 0 any, above 0 mpv's --sid;
    // `subFiles` sidecars, `subTitles` their names for the OSC, `subLangs`
    // the languages to prefer; `loop`, `shuffle` and `playlistStart` (-1
    // its first) for a playlist; `transcodeOffsetSec`; `plexToken` and
    // `jellyfinToken` (Jellyfin's and Emby's) for a server's stream;
    // `muteAudio`; `oscMode` ("ambient"); `imageDurationSec` and
    // `imageContent` for stills; `extraArgs`, mpv options of the player's
    // own; `extraUrls`, more of the playlist after `url`.
    Q_INVOKABLE void loadAndPlay(const QVariantMap &request);
    // What the first video needs, made ready ahead off the app's thread:
    // what the mpv binary says of its options (--list-options, kept in the
    // data folder's mpv-options.json by the binary's path, size and time),
    // and where videos play inside the window (Transparent Background)
    // libmpv and the libraries under it. A video that starts first waits for
    // what it needs, as it would without this.
    void warmUp();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void seekTo(int positionMs);
    // A key for mpv, as its keypress command takes it ("UP", "ENTER"). Back,
    // "ESC" or "BS", is acted on here instead (backKey()) unless mpv's own
    // deck menu or screen saver is up, which take it first. A key's repeats
    // (autoRepeat: Qt's for a key held on a keyboard or remote, InputManager's
    // for a pad's button) hold the key down in mpv instead (keydown), which
    // repeats it at its own pace for as long as it is down, and let it go
    // (keyup) when releaseKeys() says so, or when no repeat has come for a
    // moment: sent as presses, one per repeat, they queued up in a busy
    // player and ran on after the key was let go. A view that forwards keys
    // calls releaseKeys() as a key is let go.
    Q_INVOKABLE void sendKey(const QString &key, bool autoRepeat = false);
    Q_INVOKABLE void releaseKeys();
    Q_INVOKABLE void showOsdSkipPrompt();
    Q_INVOKABLE void clearOsdPrompt();

    // True only on devices whose smooth-playback decode path can't crop/zoom (the
    // Pi 3 DRM-overlay path). Settings offers its "1080p Playback" row only
    // where the smoothness-vs-crop trade-off actually exists, and marks it
    // unavailable elsewhere.
    Q_INVOKABLE bool hasSmoothPlaybackTradeoff() const;
    // What of a Video Arguments line isn't handed to mpv (player/VideoArgs.h),
    // its words as typed; empty where all of it is.
    Q_INVOKABLE QString videoArgumentsLeftOut(const QString &line) const;

    // The module whose views are open (Main.qml, as its loader changes), for
    // the settings a module can override: its own Scaling.
    Q_INVOKABLE void setActiveModule(const QString &moduleId) { m_activeModule = moduleId; }

    // Transparent Background (app setting "transparent_background": how solid
    // the menus' ground is over the picture, 0 to 100 on Settings' TRANSPARENT
    // ... SOLID slider, or Off, the default): video is played inside the app's own
    // window (EmbeddedMpv) rather than by an mpv process over it, so the menus
    // can be drawn over the picture. Back from playback then returns to the
    // menus and leaves the video playing behind them: the module takes it as
    // stopped (it saves where it got to, and goes back), while the picture
    // and the sound go on. Choosing the same thing again brings it back full
    // screen where it is; playing anything else, Main.qml's STOP, a takeover
    // or the setting turned off ends it.
    //
    // Needs libmpv, opened at run time. embeddedMissing() is whether it is
    // known not to be there, for the setting's row: opening it, with the two
    // hundred libraries it brings, takes a good part of a second on a Pi
    // after a boot, so the first ask opens it off the app's thread and says
    // false, and embeddedChecked() follows once it is known.
    Q_INVOKABLE bool embeddedMissing();
    // Whether a value of "transparent_background" asks for it: a solidity, 0
    // to 100, or On or Dim, its first values; Off (the default when unset)
    // and anything else is off. The one reading of it, the app's own here
    // and Settings' through Main.qml's backgroundOn().
    Q_INVOKABLE bool asksForTransparentBackground(const QVariant &value) const;
    bool videoActive() const;
    bool background() const { return m_background; }
    // Whether back is this controller's now, whichever view has the keys: a
    // session on its way, an mpv process playing (the screen is its, and on a
    // Pi the app's window is hidden meanwhile), or a video inside the app's
    // window in front of the menus, which covers every view. Nothing of the
    // app's can be asking for back then but the player that would send it
    // here (sendKey()). InputManager asks at each back (main.cpp), and sends
    // it here at once, as it sends the media keys.
    bool takesBack() const;
    // Ends a session playing behind the menus.
    Q_INVOKABLE void stopBackground();
    // Called by a player right after loadAndPlay(): how to take the session
    // back to full screen once it plays behind the menus, as
    // { module, title, params }, params being the player view's navParams.
    // Choosing the main menu's row for it opens the module's player with
    // them, which takes the session back (takeBack), or calls loadAndPlay()
    // with its very command line, which does the same. Every loadAndPlay()
    // clears it, so a player that notes nothing leaves no row.
    Q_INVOKABLE void noteSession(const QVariantMap &note);
    QVariantMap backgroundNote() const { return m_background ? m_sessionNote : QVariantMap(); }
    // Its player's menu left the session with Browse, an mpv process having
    // ended for the menu (Transparent Background off): it stopped there, where
    // its player saved it, and its note stays as leftNote until the next
    // loadAndPlay(). Its player, opened again with the note's params, starts
    // it where it was saved without asking.
    Q_INVOKABLE void leaveSession();
    QVariantMap leftNote() const { return m_leftNote; }
    QString lastError() const { return m_lastError; }
    QString lastErrorDetail() const { return m_lastErrorDetail; }
    bool playerFailed() const { return m_playerFailed; }
    // A player that goes back without a word on the screen when its video
    // failed (no PlaybackNotice) says so in the log through this, in one
    // line, `[<player>] <playing>: playback failed: <why>`: which player,
    // what it was playing (a title, a name) and why, `why` where the player
    // has it in a server's words, else lastError and lastErrorDetail. The
    // tokens are blanked as in the controller's other lines, and every
    // address is cut down to its scheme and host, whoever wrote it: a media
    // server's stream has the account's token in it.
    Q_INVOKABLE void logFailure(const QString &player, const QString &playing, const QString &why = QString());
    // The session behind the menus, full screen again where it is, for the
    // player it belongs to (backgroundNote says whose it is): false when
    // there is none, and the player starts its video as it would any. It
    // carries on where it is: what the player saved as back left it can't
    // say where that is (nothing near its start or end is saved).
    Q_INVOKABLE bool takeBack();
    // A player with a playback menu of its own says so in its note (menu:
    // true): back then has it open the menu, the session staying its
    // player's, where any other player takes back as stopped and goes back
    // to its menus. Played inside the window (Transparent Background), the
    // video goes on under the menu: playerMenuRequested() opens it,
    // closePlayerMenu() takes the picture back to full screen, and
    // leavePlayerMenu() does what back always did, for the menu's way to its
    // module's browser: playbackEnded "stopped", the video playing on behind.
    // Played by an mpv process, which has the screen while it plays, the
    // video ends for the menu (backFromProcess): playbackEnded with reason
    // "menu", nothing playing under it, and the player starts it again where
    // it was as the menu closes.
    Q_INVOKABLE void closePlayerMenu();
    Q_INVOKABLE void leavePlayerMenu();
    // Sets a property of the session that plays, for a setting changed while
    // it plays: speed, panscan, loop-playlist and the like. Without a session
    // (a player's menu where its process ended) it does nothing: the next
    // one starts with the setting.
    Q_INVOKABLE void setVideoProperty(const QString &name, const QVariant &value);
    // A module's Scaling chosen in its player's menu (PlayerMenu), its
    // "video_scaling" as saved, on the session that plays, as sessionArgs()
    // starts one with it: "Default" (or none) is the app's (videoScaling()).
    // Without a session it does nothing, as setVideoProperty().
    Q_INVOKABLE void applyScaling(const QString &scaling);
    // Settings → Sound → Audio Output changed: a video playing behind the menus moves
    // to the card chosen at once (AudioOutput).
    void followAudioOutput();
    // Settings → TV / Movie → Scaling ("video_scaling") or Video Levels
    // ("video_output_levels") changed: a video playing behind the menus takes
    // it at once, as a session starts with it (sessionArgs()).
    void followVideoSetting(const QString &key);
    // The embedded session's newest picture, and the size to draw it at
    // (VideoSurface).
    QImage videoFrame() const;
    // The embedded session is drawn on the GPU, and its newest picture
    // there, taken as the scene graph shows it (VideoSurface).
    bool videoOnGpu() const;
    EmbeddedMpv::GpuFrame videoGpuFrame();
    void setVideoTargetSize(const QSize &size);
    // Whether the VideoSurface is on screen: hidden (behind a solid ground),
    // the session's pictures are drawn small, for no one (EmbeddedMpv::setShown).
    void setVideoShown(bool shown);

    // Which display fullscreen playback should open on, matching the UI's
    // app-level "display_index" (index into QGuiApplication::screens(), plus
    // that screen's QScreen::name()). main.cpp calls this once at startup;
    // index 0 (the default) adds no mpv args at all. Desktop launches only —
    // the headless VT-handoff path is unaffected.
    void setTargetDisplay(int index, const QString &screenName);
    // That display: whether it is a TV's tube (DisplayOutput::isTube()),
    // which shows the picture 4:3 whatever its mode's pixels, and its size in
    // pixels. mpv is told a tube's shape, and Logo Image is made for the
    // screen a process draws on (sessionArgs()). main.cpp calls this once at
    // startup.
    void setScreen(bool tube, const QSize &size);

signals:
    void embeddedChecked();
    void positionChanged(int ms);
    void durationChanged(int ms);
    void playlistPosChanged(int pos);
    // The session's first picture is up, once: a still one too, whose
    // position never leaves 0.
    void pictureShown();
    // Emitted exactly once when mpv exits, with the reason it ended:
    //   "eof"     — file played to its natural end. (What a module does with this
    //               is its own concern.  as an example: Plex may autoplay the next episode)
    //   "stopped" — user quit/stopped before the end (also the safe default for a
    //               crash/kill with no end-file event).
    //   "failed"  — mpv exited with an error (code 2 — file could not be played;
    //               Up to the module as to when/how to use; for example Plex retries when transcoding),
    //               or never got going (not installed, couldn't be started, the
    //               screen another's): lastError says which, playerFailed whether
    //               it was the player's own.
    //   "menu"    — the process ended for its player's menu (back, for a player
    //               whose note says menu: true, see closePlayerMenu): the player
    //               opens it, and starts the video again where it was as it closes.
    // A single signal (rather than one per reason) is deliberate: a Player view
    // connects one handler and branches on `reason`, so it can never silently drop
    // a case the way an unhandled per-reason signal would.
    void playbackEnded(int finalPositionMs, int finalDurationMs, const QString &reason);

    void skipRequested();
    void videoActiveChanged();
    void backgroundChanged();
    void leftNoteChanged();
    void lastErrorChanged();
    void playerMenuRequested();
    void videoFrameReady();
    // The OSC's SUBTITLE button when the sub is burned into the stream and mpv
    // has nothing to cycle (see `sub-cycle` in scripts/mpv-osc.lua). The module
    // owns the change — typically stop, re-request the stream, relaunch.
    void subtitleCycleRequested();
    // The OSC's AUDIO button when the track is baked into the stream and mpv has
    // nothing to cycle (see `audio-cycle` in scripts/mpv-osc.lua). As above, the
    // module owns the change.
    void audioCycleRequested();

private slots:
    void onProcessFinished();
    void onIpcReadyRead();

private:
    // Hardware video-decode profile, detected once from /proc/device-tree/model.
    enum class VideoProfile { Pi3, Pi4, PiFullKms, Generic };

    void sendCommand(const QJsonArray &args);
    // Where a session's files are (the paths below), in a folder of the
    // user's own (util/RuntimeFiles.h); asked for each session.
    void placeRunFiles();
    // What a player asked loadAndPlay() for, as it asked it: made once there,
    // from its fields of the same names, and handed on to what makes the
    // session of it.
    struct PlaybackRequest {
        QString url;
        float startSeconds = 0.0f;
        int audioTrack = -1;
        int subTrack = -1;
        QStringList subFiles;
        QStringList subLangs;
        bool loop = false;
        int playlistStart = -1;
        float transcodeOffsetSec = 0.0f;
        QString plexToken;
        bool muteAudio = false;
        QString oscMode;
        bool shuffle = false;
        QStringList subTitles;
        float imageDurationSec = 0.0f;
        bool imageContent = false;
        QStringList extraArgs;
        QString jellyfinToken;
        QStringList extraUrls;
        static PlaybackRequest fromMap(const QVariantMap &map);
    };
    // loadAndPlay() past its request's fields.
    void play(const PlaybackRequest &request);
    // The mpv options for a session, up to how its picture is shown; what
    // plays comes after them, behind a "--". In three parts, in this order:
    // the session's connection, log, OSD and scripts with their options
    // (scriptArgs()); what plays and how, from where it starts and its
    // tracks to the sound and what fetching it takes (trackArgs()); and how
    // its picture is shown, as Settings has it (presentationArgs()).
    QStringList sessionArgs(const PlaybackRequest &request, bool embedded);
    QStringList scriptArgs(const PlaybackRequest &request, bool embedded);
    // Settings → TV / Movie → Channel Logo for scriptArgs(): its corner (""
    // while it is off, or mpv-logo.lua isn't there), and the size of Logo
    // Image's overlay made for the session (0 for OSD/OS's own logo).
    struct ChannelLogo {
        QString corner;
        int width = 0;
        int height = 0;
    };
    ChannelLogo channelLogo(bool embedded);
    QStringList trackArgs(const PlaybackRequest &request, bool embedded) const;
    QStringList presentationArgs(bool embedded) const;
    // Whether an option is one presentationArgs() gives: a session behind
    // the menus chosen again is the same session whatever they are, and
    // takes the new ones (loadAndPlay()).
    static bool presentationOption(const QString &arg);
    // An mpv process for a session: args its options, media what plays.
    void startProcess(QStringList args, const QStringList &media);
    // A process's command line is any account's to read while it runs (ps,
    // /proc/<pid>/cmdline), so what the log would blank (redactSecrets()) is
    // taken off it, a media server's token above all, and handed to mpv in
    // two files of the user's own among the run's, written anew for each
    // process and gone with its session (closeIpc()):
    //  - its HTTP headers (Plex's token, Jellyfin's and Emby's
    //    authorization), always, and its subtitle files where the address of
    //    one holds a token (Emby's api_key; all of them then, so that they
    //    keep their order), as the lines of a config file mpv reads with
    //    --include;
    //  - what plays, where it is all http or https addresses and one of them
    //    holds a token or a sign-in (Emby's stream), as a playlist mpv reads
    //    with --playlist. mpv takes no other protocol from a playlist, so an
    //    address of another kind stays where it was.
    // False when a file couldn't be written: nothing is started then, rather
    // than with the secret on the command line after all. A session inside
    // the window has no command line, and is given its options as they are.
    bool offCommandLine(QStringList &options, QStringList &media);
    // `then` once the screen is free (screenBusy()), looked at again every
    // few milliseconds until it is: for the session loadAndPlay() asked for
    // as `serial`, and never once another has been asked for since.
    void whenScreenFree(int serial, std::function<void()> then);
    // The session loadAndPlay() asked for (serial), started once the screen
    // is free (whenScreenFree()).
    void launchAfterRetirement(int serial, const QStringList &args,
                               const QStringList &media, bool embedded);
    // stop() before that session started: its player is told it stopped
    // ("stopped", or "menu" for back on a player with a menu of its own) once
    // the screen is free, and back with the app.
    void stopAfterRetirement(int serial, int positionMs, const QString &reason);
    // A session that shows nothing (MpvController.cpp, startTimedOut()):
    // watched from its mpv's start (watchStart()) until its first picture
    // (notePicture()), tried once more without the hardware decoder
    // (relaunch()), then ended as failed. logStartState() writes what its mpv
    // was doing to the log.
    void watchStart();
    void noteStarted();
    void notePicture();
    void startTimedOut();
    void relaunch();
    void logStartState(const char *what);
    // A session mpv calls failed for its sound alone, and the end it had.
    bool playedWithoutSound() const;
    static QString endOfSilent(int positionMs, int durationMs);
    // "mpv showed no picture in 25 seconds", with what mpv itself said.
    QString startFailureDetail(const QString &mpvSaid) const;
    // The session's process told to quit, and killed if it doesn't, without
    // waiting for it: the next one waits (screenBusy()).
    void retireProcess();
    // True while the next session must wait: the process loadAndPlay()
    // retired for it is still on its way out, or the screen is being handed
    // back to the app (handBackScreen()). A retired process that outlives its
    // kill is given up on after a few seconds, so that the menus come back.
    bool screenBusy();
    // The screen back from the mpv process that had it, then `then`. Headless,
    // after DisplayHandoff's settle delay, as when a process ends; else at once.
    void handBackScreen(std::function<void()> then);
    // A session that never got going ends as one that just did: the screen
    // back, then playbackEnded(0, 0, reason) for the launch still current.
    void endAtOnce(const QString &reason);
    // The IPC down after a session, the position and duration it got to out.
    // A position not reported yet goes to the views now when drained (the
    // session's mpv ended, its player is told next), else is handed back as
    // owed, or dropped where nobody is to be told (the next session asked).
    void closeIpc(bool drain, int *pos, int *dur, bool *owed = nullptr);
    // mpv's position as it comes (every frame) reaches the views at most every
    // kPositionReportMs: at once when it is the first of a session or of a
    // playlist's video, a seek's or a pause's; otherwise the latest is told
    // as that while is up. flushPosition() tells one waiting at once.
    void reportPosition();
    void flushPosition();
    void emitPosition();
    // Transparent Background is on, and libmpv is there to play inside the app.
    bool transparentBackground() const;
    // The setting alone, without opening libmpv to see whether it is there.
    bool transparentBackgroundAsked() const;
    // The decode and drawing flags for a session played inside the app, as
    // it is drawn: on the GPU (gpu), or by the software renderer.
    void appendEmbeddedVideoArgs(QStringList &args, bool gpu) const;
    // The player inside the app, made when first needed.
    EmbeddedMpv *embeddedPlayer();
    void startEmbedded(const QStringList &args);
    // Ends an embedded session without a word to its module: as a process
    // replaced by the next is, or one left playing behind the menus. One its
    // player still had is told it ended so (reason).
    void endEmbedded(const QString &reason = QStringLiteral("stopped"));
    void onEmbeddedFinished(const QString &lastEndReason);
    // What an embedded session was as it went: the position and duration it
    // got to, and whether it was behind the menus, its player's menu open.
    struct EmbeddedEnd {
        int pos = 0;
        int dur = 0;
        // Its last position not reported yet (reportPosition()), for its
        // player to hear before the end.
        bool owed = false;
        bool wasBackground = false;
        bool wasMenu = false;
    };
    // Its end, replaced or over, for either of the above: the control
    // connection down (closeIpc(), drain as there), its command line and
    // note forgotten, full screen no more, and videoActive false.
    EmbeddedEnd closeEmbeddedSession(bool drain);
    // Back during an embedded session: the menus come back over the picture.
    void detachToMenus();
    // Back during a session in an mpv process: it ends, its player's menu
    // opening in its place if it has one.
    void backFromProcess();
    // Back from the player's view (sendKey "ESC" or "BS"): to mpv while its
    // deck menu or screen saver is up, which take it; else acted on here.
    void backKey(const QString &key);
    // The session behind the menus chosen again: full screen, sought to
    // startSeconds unless that is where back left it; where it is for a
    // negative one.
    void reattach(float startSeconds);
    VideoProfile detectVideoProfile() const;
    // Appends the profile-specific --vo/--gpu-context/--hwdec flags (honouring the
    // app-level "mpv_video_args" override) to a forming mpv argument list.
    void appendVideoArgs(QStringList &args) const;
    // mpv's OSD (the deck's menu, scripts/mpv-osc.lua's \fnVCR OSD Mono) in
    // the app's VCR font from assets/fonts, for an mpv process and the player
    // inside the window alike (sessionArgs()). On macOS and Windows, whose
    // libass finds fonts through CoreText and DirectWrite, not fontconfig, a
    // separate process can't see the app's fonts: --osd-fonts-dir loads them
    // into its libass. On Linux and the BSDs, nothing: fontconfig finds the
    // font through the FONTCONFIG_FILE each is started with
    // (fcoverride::write()).
    QStringList osdFontArgs() const;
    // App-level "smooth_playback" setting (default ON). On the Pi 3 this selects the
    // smooth zero-copy overlay path; turning it OFF restores the crop-capable scaler path.
    bool smoothPlaybackEnabled() const;
    // App-level "auto_crop" setting (default OFF), from before Scaling: its ON
    // reads as Pan & Scan while no Scaling has been chosen.
    bool autoCropEnabled() const;
    // The Scaling in force for a module's video ("Letterbox", "14:9", "Pan &
    // Scan", "Anamorphic"): the module's own "video_scaling", unless it is
    // "Default", then the app's.
    QString videoScaling(const QString &module) const;
    // What a Scaling is to mpv: keepaspect off for Anamorphic alone, and
    // panscan 1 for Pan & Scan, 0.43 for 14:9 (14:9 of a 16:9 picture), else
    // 0. The one place a Scaling becomes mpv's properties, for a session's
    // command line (sessionArgs()) and for one that plays; the OSC scripts'
    // CROP button (scripts/osdos-osd.lua) steps through the same four inside mpv.
    struct ScalingProperties {
        bool keepaspect;
        double panscan;
    };
    static ScalingProperties scalingProperties(const QString &scaling);
    // True when the active decode path can't crop (Pi 3 overlay path with smooth
    // playback ON): --panscan blanks the video there. Gates the Scalings that
    // crop and tells the OSC scripts to hide their CROP button.
    bool cropUnavailable() const;
    // App-level "video_output_levels" setting (default "Auto"). Returns the mpv
    // value for --video-output-levels ("limited"/"full"), or empty on Auto/unset.
    QString videoOutputLevels() const;

    // Owner token handed to DisplayHandoff, so the app can tell who has the screen.
    static constexpr const char *kHandoffOwner = "mpv";

    AppCore        *m_appCore      = nullptr;
    QString         m_activeModule;
    // The module whose video the session plays: the one open as it started,
    // while another view (Settings) may be open over a video behind the menus.
    QString         m_sessionModule;
    EmbeddedMpv    *m_embedded     = nullptr;
    // embeddedMissing()'s look at libmpv: asked for, and over.
    bool            m_embeddedAsked = false;
    bool            m_embeddedKnown = false;
    bool            m_background   = false;
    int             m_detachPositionMs = 0;
    // The embedded session's command line, to know it when it is asked for again.
    QStringList     m_sessionArgs;
    QVariantMap     m_sessionNote;
    // The session left with Browse (leaveSession).
    QVariantMap     m_leftNote;
    // Back has its player's menu open over the picture (see closePlayerMenu).
    bool            m_playerMenu   = false;
    // The process is quitting for its player's menu (backFromProcess).
    bool            m_menuOnExit   = false;
    // mpv's deck menu (mpv-osc.lua) or screen saver (mpv-screensaver.lua) is
    // up over the picture: each says so as it shows and hides
    // (script-message osdos-osd-menu / osdos-screensaver, shown or hidden),
    // and takes back itself meanwhile (backKey()).
    bool            m_oscMenuShown = false;
    bool            m_saverShown   = false;
    // The VideoSurface is on screen (setVideoShown).
    bool            m_videoShown   = true;
    // loadAndPlay() starts its session a tick later (see play()): the
    // session asked for last, and whether one is on its way, starting where.
    int             m_launchSerial = 0;
    bool            m_launchPending = false;
    int             m_pendingStartMs = 0;
    QSize           m_videoTargetSize { 640, 480 };
    DisplayHandoff *m_handoff      = nullptr;
    VideoProfile  m_videoProfile  = VideoProfile::Generic;
    QProcess     *m_process        = nullptr;
    QPointer<QProcess> m_retiringProcess;
    QElapsedTimer m_retireClock;           // since m_retiringProcess was told to quit
    bool          m_handingBack    = false; // handBackScreen() under way
    MpvSocket    *m_ipc            = nullptr;
    bool          m_ipcWanted     = false;
    // The control connection went while wanted, and is being made again.
    bool          m_reconnecting  = false;
    // Commands asked while the connection is wanted but not there yet (a
    // session's first moments, a break): sent as it comes (sendCommand()).
    QList<QJsonArray> m_commandsWaiting;
    // The key held down in mpv for its repeats (sendKey()), and the timer
    // that lets it go when no repeat has come for a moment.
    QString       m_keyDown;
    QTimer       *m_keyUpTimer     = nullptr;
    QTimer       *m_watchdogTimer  = nullptr;
    // The session's start, watched (watchStart()): what it was started
    // with, since when, whether its first picture has come, whether its mpv
    // was given a hardware decoder, whether it was told to do without one
    // and whether its process has been started again without one, and that
    // it was ended for showing nothing.
    QTimer       *m_startTimer     = nullptr;
    QElapsedTimer m_startClock;
    QStringList   m_launchArgs;
    QStringList   m_launchMedia;
    // Settings → Sound → Audio Output's card for the session, worked out as
    // it is asked for: on its command line (trackArgs()) and in its process's
    // environment (startProcess()), a second try's too.
    AudioOutput::Player m_sound;
    bool          m_started        = false;
    bool          m_pictureShown   = false;
    bool          m_hardwareDecode = false;
    bool          m_softwareAsked  = false;
    bool          m_softwareRetry  = false;
    bool          m_startFailed    = false;
    qint64        m_lastIpcEventMs = 0;
    bool          m_paused         = false;  // mirrors mpv's pause property (watchdog exemption)
    QString       m_appRoot;
    QString       m_dataRoot;
    // The session's files (placeRunFiles()); "" where there is no folder for
    // them, and mpv is then given none. On Windows the socket is a named pipe.
    QString       m_socketPath;
    QString       m_inputConfPath;
    QString       m_logFilePath;
    QString       m_subInfoPath;       // JSON map: external sub URL -> friendly name (for the OSC)
    // What a process is handed in files rather than on its command line
    // (offCommandLine()): options, and what plays.
    QString       m_privateOptionsPath;
    QString       m_privateMediaPath;
    // Settings → TV / Movie → Logo Image read as mpv's raw overlay (mpv-logo.lua):
    // the file, the picture and size it was last made from (made again for
    // another), and the overlay's size.
    QString       m_logoOverlayPath;
    QString       m_logoOverlayFor;
    int           m_logoOverlayWidth = 0;
    int           m_logoOverlayHeight = 0;
    QString       m_lastEndFileReason;  // mpv end-file "reason" for the current session
    QString       m_lastEndFileError;   // and its "file_error", when the reason is "error"
    // mpv's first line of its own on what went wrong, from the process's
    // output: "[ffmpeg] https: HTTP error 404 Not Found".
    QString       m_firstMpvError;
    QString       m_lastError;          // lastError, lastErrorDetail, playerFailed
    QString       m_lastErrorDetail;
    bool          m_playerFailed = false;
    // A failed session's lastError and its detail: the player's own failure
    // (player), or the video's.
    void setFailure(const QString &error, const QString &detail, bool player);
    // Set when this session passed --start; cleared once mpv has applied it. See
    // onIpcReadyRead's playback-restart handling for why the option can't just stay set.
    bool          m_pendingStartClear = false;
    int           m_position     = 0;
    // Its reports to the views (reportPosition()): when the last was made,
    // that one is waiting to be, the timer that makes it, and that the next
    // is to be made at once.
    QElapsedTimer m_positionClock;
    bool          m_positionDue  = false;
    bool          m_positionNow  = true;
    QTimer       *m_positionTimer = nullptr;
    int           m_duration     = 0;
    int           m_playlistPos  = -1;
    bool          m_headlessMode = false;
    int           m_displayIndex = 0;   // see setTargetDisplay()
    QString       m_displayScreenName;
    bool          m_tubeScreen   = false;   // see setScreen()
    QSize         m_screenSize;             // in pixels; see setScreen()
    bool          m_hasMpvOscScript     = false;
    bool          m_hasAmbientOscScript = false;
    bool          m_hasMediaKeysScript  = false;
};
