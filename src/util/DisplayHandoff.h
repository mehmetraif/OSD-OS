#pragma once
#include "../modetest/ModeLine.h"
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <atomic>
#include <functional>
#include <optional>

class QTimer;

#ifdef Q_OS_LINUX
#include <xf86drm.h>
#include <xf86drmMode.h>
#include <string>
#include <vector>

// One settable property of a KMS object (the connector, the CRTC or one of
// its planes) as Qt had it when a hand-off began.
struct DrmPropValue {
    uint32_t    object = 0;
    uint32_t    prop   = 0;
    uint64_t    value  = 0;
    std::string name;
};

struct DrmSavedState {
    uint32_t crtcId      = 0;
    uint32_t connectorId = 0;
    uint32_t connectorType = 0; // DRM_MODE_CONNECTOR_*
    uint32_t fbId        = 0;
    int      x           = 0;
    int      y           = 0;
    drmModeModeInfo mode = {};
    bool     valid       = false;
    // With Qt on atomic KMS (QT_QPA_EGLFS_KMS_ATOMIC): the plane showing
    // Qt's frames, the CRTC's MODE_ID property, and every settable property
    // of the connector, the CRTC and its planes as Qt had them, which the
    // hand-back commits again whole (restoreAtomic()).
    uint32_t planeId     = 0;
    uint32_t modeProp    = 0;
    std::vector<DrmPropValue> props;
};

// A frame buffer of the hand-off's own (a dumb buffer, XRGB8888, mapped): the
// cover, what the screen shows while the child starts and what the child
// puts back as it ends (see acquire()); and the frame a mode of the child's
// own is set with, which has that mode's size (see setMode()).
struct DrmCover {
    int      fd     = -1;
    uint32_t handle = 0;
    uint32_t fbId   = 0;
    uint32_t width  = 0;
    uint32_t height = 0;
    uint32_t pitch  = 0;
    uint64_t size   = 0;
    unsigned char *pixels = nullptr;
    bool     shown  = false;    // on the CRTC as this hand-off began
    bool     black  = false;
};
#endif

// Brackets a fullscreen external process on headless Linux (RPi Lite / EGLFS),
// where Qt owns the DRM device and a child that wants the screen can't simply
// open a window over ours.
//
// One instance owns the hand-off for the whole app, so two subsystems can never
// both believe they hold the screen: acquire() takes an owner token and refuses
// if a different owner already holds it.
//
// The ORDER HERE IS LOAD-BEARING and was established against real Pi hardware —
// do not reorder it, and do not re-implement these ioctls in a new caller:
//
//   acquire():  the app stops drawing  ->  VT switch  ->  drmDropMaster  ->  save CRTC state
//     Drawing stops FIRST (the drawing switch, main.cpp: the window hidden);
//     with a cover painter set, once the cover is up (below), the child not
//     started yet. Neither the VT switch nor the master drop pauses Qt EGLFS: drawing on,
//     every frame it drew through a whole game was a flip refused (EACCES), and
//     Qt's atomic path keeps each refused flip's properties in its next commit,
//     so the first commit after a long game carried thousands of them and was
//     refused (EINVAL) with every one after it, on a Pi 5. On kernels 5.8+
//     drmSetMaster() returns EACCES for non-root while any other process holds
//     master, and Qt EGLFS runs VT_AUTO and never calls drmDropMaster() itself.
//
//     Then the cover (with a cover painter set): master taken again for a
//     moment, the CRTC set to a frame buffer of our own holding the app's
//     last frame, master dropped. A frame Qt draws without master is never
//     shown (its commit fails with EACCES, and Qt 6.8 waits for no flip
//     after a failed commit).
//
//   release():  drmSetMaster  ->  restore CRTC (and clear the cursor)  ->  VT switch back
//               ->  the app draws again
//     Exactly the inverse. The child's cleanup leaves the CRTC off
//     (CRTC_ACTIVE=0) or as the child had it, and EGLFS, which sets the mode
//     only on its first frame and from then on only flips a frame buffer onto
//     its plane, gets EINVAL on every flip after. With Qt on atomic KMS the
//     restore is one atomic commit of what Qt had as the hand-off began
//     (saved by acquire()): the mode, the CRTC on, and every settable property
//     of the connector, the CRTC and its planes; LEGACY drmModeSetCrtc when
//     that is refused, and with Qt on legacy KMS. Either restores the cover,
//     black by then, where there is one, and Qt's last frame buffer otherwise.
//     Master refused (a child on its way out, stuck in the graphics driver)
//     is asked for again, all that was saved kept and the app drawing nothing,
//     for ten seconds; then the screen is lost, as below.
//
//   After the hand-back: Qt's flips counted for a few seconds (its own
//     "Failed to commit atomic request" warnings against the frames it
//     draws). When every frame it draws is refused, the screen is lost to it
//     for good, as a Pi 5 on its DPI output showed (EINVAL on every flip after
//     a game): the state of the screen goes to the log, and screenLost()
//     starts the app again (main.cpp), which sets its mode afresh.
//     The default 200 ms defer lets the child's last pending KMS commit clear in
//     the vc4 driver; commit too early and EGLFS gets EBUSY repeatedly, drops its
//     DRM pipeline, and the kernel falls back to the text console on Qt's VT.
//     200 ms is more than three VSync periods at 60 Hz.
//
//   The cover: a child that sets a mode of its own (SDL's KMS/DRM backend,
//     RetroArch's, mpv's) saves the CRTC as it found it and sets it back as it
//     ends, a moment before it exits. That was Qt's last frame: the loading
//     screen the game or the video started behind, put back on the screen
//     at the end and shown until the app drew again. With the cover it finds
//     a frame buffer of ours instead, which shows the same picture while it
//     starts and is blacked out once its own picture is up, so that what it
//     puts back as it ends is black.
//
//   A mode of the child's own (setMode(), between acquire() and the child's
//     start): a game played on its own lines and refresh rate. Qt has let go
//     of the screen by then and its state is saved, so master is taken for a
//     moment, as for the cover, and the CRTC set by the legacy call to that
//     mode on a black frame buffer of the mode's own size (Qt's is the
//     menu's size, which the kernel would refuse under a mode any larger
//     either way). The child must then keep the mode it finds: the programs
//     OSD/OS starts so look only among the connector's own modes
//     (osdos_keepmode, src/modetest/KeepMode.c, shows them the one the
//     screen is on). The mode is only ever one whose line rate the screen is
//     on already (modetest::safeFor()): a monitor made for one line rate can
//     be damaged by another. Nothing more is needed to put the app's mode
//     back: release() restores what acquire() saved, the mode with it, by
//     the atomic commit or the legacy call, whichever path the hand-back
//     takes, at the child's end, at its crash, when its start fails and at
//     shutdown alike. Nothing of it is written anywhere: should the app
//     itself die in mid-game, the next start sets the display output's own
//     mode as every start does.
//     A Raspberry Pi 3's and 4's DPI output is their firmware's (fake KMS,
//     its connector a DSI one): the kernel hands it every mode and says
//     every one was set, whatever the firmware did with it. So the first
//     mode asked for there is preceded by a trial, once (firmwareTakesModes()):
//     the screen's own mode a few lines longer, on the frame it shows
//     already, its refresh rate measured before and after. Where the rate
//     didn't follow, no mode is set, then or later (modesIgnored()).
//
// On macOS and on desktop Linux (X11/Wayland present) there is no DRM/VT work
// — the child just opens a window over ours — so acquire() still returns 0,
// but it still records the owner so held/heldChanged track a logical hand-off
// (InputManager can release its SDL pads for the child).
class DisplayHandoff : public QObject {
    Q_OBJECT
    // True while a child has the screen (a hand-off is held). On headless
    // Linux nothing Qt draws meanwhile reaches it; everywhere, QML reads it as
    // root.screenHandedOff (Main.qml), so that animations rest until it is
    // back, leaving the CPU to the child (LoadingScreen).
    Q_PROPERTY(bool held READ held NOTIFY heldChanged)
    // True while a program that has uses of its own for every key (a script's,
    // a game, a browser) has the screen on a console. What is typed in it
    // reaches the app as well there, both reading the keyboard's own device:
    // Ctrl+Q is the program's then, not the app's (Main.qml). Not a video's
    // mpv, which leaves Ctrl+Q to the app, nor on a desktop, where the keys
    // go to one window alone.
    Q_PROPERTY(bool programHasKeys READ programHasKeys NOTIFY heldChanged)
public:
    explicit DisplayHandoff(QObject *parent = nullptr);
    ~DisplayHandoff() override;

    bool held() const { return !m_owner.isEmpty(); }
    bool programHasKeys() const { return held() && isHeadless() && m_owner != QLatin1String("mpv"); }

    // True when Qt owns the display directly (EGLFS/DRM) rather than through a
    // compositor, which is the only case that needs a hand-off.
    static bool isHeadless();

    // True while this owner holds a hand-off, whether or not it found a VT to
    // return to. Callers use it as a re-entrancy guard: acquiring twice without
    // releasing would overwrite the saved VT with the free one we just switched
    // to, and look for Qt's DRM fd after its master is already dropped.
    bool    isHeldBy(const QString &owner) const;
    QString currentOwner() const { return m_owner; }
    // Who held the screen last, once it is back: for the log's line on how
    // long the way back took (main.cpp).
    QString lastOwner() const { return m_lastOwner; }
    // Milliseconds since the screen was last asked back (releaseDeferred(),
    // releaseNow()), as the child ended; -1 before it ever was.
    qint64 sinceReleaseAsked() const { return m_releaseAsked.isValid() ? m_releaseAsked.elapsed() : -1; }

    // False when the CRTC state captured by acquire() is unusable, meaning the
    // post-exit restore will NOT be able to put the display back. A caller that
    // can decline (a script launcher, which would otherwise strand the user on a
    // black screen with no way home) should check this and refuse; mpv
    // deliberately does not, because playback has always proceeded in this case.
    //
    // ONLY MEANINGFUL WHEN acquire() RETURNED > 0. It is also false on macOS and
    // on desktop Linux, where there is no CRTC to save and nothing to restore —
    // treating that as "refuse" would break every non-headless target.
    bool    savedStateValid() const;

    // Returns the VT the child now has to itself (>0), or 0 when no hand-off was
    // needed (non-Linux, or a compositor is present). Returns -1 when refused
    // because a different owner already holds the screen.
    int  acquire(const QString &owner);

    // Restores the display after delayMs, then invokes onRestored. The callback
    // always runs — even if this owner never held the screen — because callers
    // use it to emit their "finished" signal, and dropping it would leave a view
    // focused over a defunct process with the app looking frozen.
    void releaseDeferred(const QString &owner, std::function<void()> onRestored,
                         int delayMs = 200);

    // Synchronous restore with no callback, for shutdown paths. Cancels any
    // pending deferred release (discarding its callback, since the object that
    // would receive it is being torn down).
    void releaseNow(const QString &owner);

    // A video mode of the child's own (a game's lines and refresh rate), for
    // the owner that holds the screen, after acquire() and before it starts
    // its child: the CRTC set to it on a black frame of its size (see the
    // top of this file), its picture shaped like the one of the mode the
    // screen was on (modetest::shapedLike(): the monitor is set up for that
    // one, so what is drawn in the mode keeps its shape on the glass; the
    // log's line says so). False, with why, and the screen as it was, where it
    // can't be: no console was handed over (a desktop, any other system, a
    // hand-off whose state couldn't be saved), the mode's line rate isn't
    // the one the screen is on (modetest::safeFor()), or the kernel refused
    // it. The log says which, in one line either way. The hand-back puts the
    // app's own mode back, as it does everything else acquire() saved.
    bool setMode(const QString &owner, const modetest::ModeLine &mode, QString *why = nullptr);
    // As setMode(), the mode the screen is on with that many pixels across
    // instead (modetest::withColumns()): its lines, its refresh rate and
    // its sync the ones the monitor holds already.
    bool setColumns(const QString &owner, int columns, QString *why = nullptr);
    // A mode set with setMode() is the hand-off's, until the screen is back.
    bool modeSet() const { return m_modeSet; }
    // Whether this screen was found to stay on its own mode whatever mode it
    // is given: none is set on it from then on. Found at the first one asked
    // for, on a Raspberry Pi whose DPI output is its firmware's (a Pi 3 and a
    // Pi 4, firmwareTakesModes()), and never anywhere else.
    bool modesIgnored() const { return m_modesTaken && !*m_modesTaken; }
    // That, as found: by firmwareTakesModes(), or by a test's stand-in.
    void setModesTaken(bool taken) { m_modesTaken = taken; }
    // In place of the screen, for tests, which have none: what setMode()
    // asks instead of the kernel, once it has found the owner holding a
    // hand-off. With one set, a hand-off touches no console and no DRM
    // device, on a Linux console too: it is the logical one a desktop has.
    // `screen` is the mode its screen is on, for setColumns().
    using ModeSetter = std::function<bool(const modetest::ModeLine &mode, QString *why)>;
    void setModeSetter(ModeSetter setter, const modetest::ModeLine &screen = {}) {
        m_modeSetter = std::move(setter);
        m_standInScreen = screen;
    }

    // In place of the kernel, for tests: whether the screen is the app's
    // again as it is asked back.
    void setScreenTaker(std::function<bool()> taker) { m_screenTaker = std::move(taker); }

    // Paints the app's frame as it is now into a cover of width x height
    // (32-bit XRGB pixels, pitch bytes a line), for a hand-off on headless
    // Linux (see the cover above); false when it can't, the hand-off then
    // going on without a cover. main.cpp sets it from the QML window.
    using CoverPainter = std::function<bool(int width, int height, unsigned char *pixels, int pitch)>;
    void setCoverPainter(CoverPainter painter) { m_coverPainter = std::move(painter); }

    // Stops (false) and starts again (true) the app's own drawing, for a
    // hand-off on headless Linux: stopped before the screen goes (after the
    // cover is painted, where there is one) and started again once it is
    // back, so that Qt attempts no flip meanwhile (see acquire() above).
    // main.cpp sets it from the QML window.
    using DrawingSwitch = std::function<void(bool draw)>;
    void setDrawingSwitch(DrawingSwitch drawingSwitch) { m_drawingSwitch = std::move(drawingSwitch); }

    // A frame Qt has drawn and handed to the screen, from any thread (the
    // render thread's QQuickWindow::frameSwapped, main.cpp): what Qt's
    // refused flips are counted against after a hand-back.
    void noteFrame() { m_frames.fetch_add(1, std::memory_order_relaxed); }

signals:
    // At the start of every acquire(), on every platform (where nothing is
    // handed over too): something is about to take the screen. A video left
    // playing behind the menus ends then (MpvController).
    void handingOff(const QString &owner);
    void heldChanged();
    // After a hand-back, every frame Qt drew was refused by the screen, or
    // the screen was never the app's again (askScreenAgain()): the menus run
    // on unseen, and only a fresh start of the app sets its mode again
    // (main.cpp starts it again in place).
    void screenLost();

private:
    int  getActiveVt() const;
    // Never returns activeVt — switching to the VT we are already on is a silent
    // no-op that leaves Qt drawing with DRM master dropped. See the definition.
    int  findFreeVt(int activeVt) const;
    int  findQtDrmFd() const;
#ifdef Q_OS_LINUX
    // Our own console in preference to /dev/tty0 — see the comment on the
    // definition; using /dev/tty0 makes the switch BACK fail with EPERM.
    int  openVtControlFd() const;
#endif
    // False when the switch could not be performed (typically no permission on
    // /dev/tty0). The caller must know, because a hand-off without the VT switch
    // leaves Qt's renderer running while DRM master is dropped.
    bool switchToVt(int vt);
#ifdef Q_OS_LINUX
    void saveDrmCrtcState(int fd);
    // Qt's own values of every settable property of object (connector, CRTC
    // or plane), for restoreAtomic().
    void saveProps(int fd, uint32_t object, uint32_t type);
    // useCover: the CRTC set to the cover (blacked out first) where one was
    // shown, else, or should that fail, to Qt's last frame buffer.
    void restoreDrmCrtcState(int fd, bool useCover);
    // What Qt had as the hand-off began, committed again whole with fbId on
    // its plane; false (nothing changed) when there is nothing saved or the
    // commit is refused.
    bool restoreAtomic(int fd, uint32_t fbId);
    // Qt's flips since the hand-back: screenLost() when every frame it drew
    // was refused (m_verifyTimer, for a few seconds after a hand-back).
    void checkFramesShown();
    // The CRTC, Qt's plane and its frame buffers as the kernel has them, and
    // whether it would take a flip of each, into the log.
    void logScreenState(int fd) const;
    // The CRTC set to a cover painted with the app's frame, master taken
    // for it and dropped again (acquire()).
    void showCover(int fd);
    // A frame buffer of that size in frame, the one there kept when it has
    // it: the cover (ensureCover()), or the frame of a child's own mode.
    bool ensureFrame(DrmCover &frame, int fd, uint32_t width, uint32_t height, const char *what);
    bool ensureCover(int fd, uint32_t width, uint32_t height);
    void blackenCover();
    // Blacked out once the child's own picture is up (m_coverTimer).
    void checkCover();
    // With a mode of the child's own set: once its picture is up, whether
    // it is on that mode still, into the log (m_modeTimer).
    void checkChildMode();
#endif
    // useCover false for shutdown: Qt's own last frame buffer put back.
    void doRestore(bool useCover = true);
    // DRM master, and with it the screen as it was; false, and nothing let
    // go of, while something else holds it.
    bool takeScreenBack(bool useCover);
    // Asked again (m_masterTimer) until it is back, the app drawing nothing
    // meanwhile; screenLost() after a few seconds of it.
    void askScreenAgain();
    // The drawing switch thrown, once each way.
    void setDrawing(bool draw);

    QString m_owner;                    // empty when not handed off
    QString m_lastOwner;                // who it was last handed to
    QElapsedTimer m_releaseAsked;       // since the screen was last asked back
    int     m_previousVt   = -1;
    bool    m_switchedVt   = false;     // did the VT switch actually succeed?
    int     m_qtDrmFd      = -1;
    QTimer *m_releaseTimer = nullptr;
    QTimer *m_coverTimer   = nullptr;
    QTimer *m_masterTimer  = nullptr;
    int     m_masterTries  = 0;
    std::function<bool()> m_screenTaker;
    std::function<void()> m_onRestored;
    CoverPainter m_coverPainter;
    DrawingSwitch m_drawingSwitch;
    bool    m_drawingStopped = false;
    std::atomic<quint64> m_frames { 0 };
    // setMode() and setColumns(): the mode `modeOn` makes for the one the
    // screen is on, `asked` for the log.
    bool changeMode(const QString &owner, const QByteArray &asked,
                    const std::function<modetest::ModeLine(const modetest::ModeLine &screen)> &modeOn, QString *why);
    std::optional<bool> m_modesTaken;   // firmwareTakesModes(), once asked
    ModeSetter m_modeSetter;
    modetest::ModeLine m_standInScreen;
    bool    m_modeSet = false;          // setMode()'s is on the screen
    QTimer *m_modeTimer = nullptr;
#ifdef Q_OS_LINUX
    DrmSavedState m_savedDrm = {};
    DrmCover      m_cover    = {};
    // Whether the firmware's DPI output takes a mode at all (see the top of
    // this file), found once. For changeMode(), which holds DRM master.
    bool firmwareTakesModes(int fd);
    // The frame a child's own mode was set with, of that mode's size, and
    // the mode as the kernel was given it.
    DrmCover        m_modeFrame = {};
    drmModeModeInfo m_childMode = {};
    // The hand-back being watched (checkFramesShown()): Qt's DRM file and
    // CRTC, the frames drawn and the flips refused before it, the checks left.
    QTimer  *m_verifyTimer   = nullptr;
    int      m_verifyFd      = -1;
    uint32_t m_verifyCrtc    = 0;
    quint64  m_framesBefore  = 0;
    quint64  m_refusedBefore = 0;
    int      m_checksLeft    = 0;
#endif
};
