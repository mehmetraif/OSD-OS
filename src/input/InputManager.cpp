#include "InputManager.h"
#include "JammaPins.h"
#include "../AppCore.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QInputMethodQueryEvent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

#include <algorithm>
#include <memory>
#include <utility>
#ifdef Q_OS_LINUX
#include <QSocketNotifier>
#include <QDir>
#include <linux/input.h>
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#endif

namespace {
// Planted in nativeScanCode of synthesized events so the keyboard detector in
// eventFilter() can tell our gamepad-originated key events from real key presses.
constexpr quint32 kSyntheticScanCode = 0x240F00D;

// Extended key ids for the Consumer Control evdev path (see
// scanNodes()) are stored in m_keyRemap as kEvdevKeyBase plus
// the raw Linux KEY_* code. Qt::Key's own values (ASCII range, or the
// "special key" range starting at 0x01000000) never reach this high, so the
// two id spaces can share one QHash with no risk of collision.
constexpr int kEvdevKeyBase = 0x02000000;

// Same idea, for a mouse button (Qt::MouseButton), some "air mouse" remotes
// wire their center/OK button as a literal left click rather than any kind of
// key, so it never generates a QKeyEvent at all. Distinct base, same QHash.
constexpr int kMouseButtonBase = 0x03000000;

// Analog stick thresholds (of ±32768). Engage above one, release below the
// other — the gap prevents flutter when the stick rests near the threshold.
constexpr Sint16 kAxisEngage  = 16384;
constexpr Sint16 kAxisRelease = 12000;

// How long an input is held, while a page waits for a press, to stop the
// wait instead of answering it (captureHeld()).
constexpr int kCaptureHoldMs = 1500;
// How long after its page's own wait is out such a wait ends by itself
// (captureControllers()): the page ends it first, unless it has gone without.
constexpr int kCaptureSlackMs = 2000;

// The pads are read this often while one is connected (about 60 times a
// second, as a frame), and with none only as often as it takes to notice one
// plugged in: SDL finds it as the poll pumps its events.
constexpr int kPadPollMs  = 16;
constexpr int kIdlePollMs = 250;

// Held-direction auto-repeat, tuned to feel like keyboard repeat in lists.
constexpr int kRepeatDelayMs    = 400;
constexpr int kRepeatIntervalMs = 100;

// How long after the pads open again as a game ends a pad's press is still
// taken for one held through it (finishReclaimJoysticks()): an evdev pad
// says what is held as it opens, a pad SDL hears only through its reports
// (reportsLate()) with its next report.
constexpr int kHandoffSettleMs = 500;
// A pad that reports only what changes sends that report once another of its
// inputs changes: when the player lets go of one of the two buttons that quit
// the game, the other comes in as a press then, however long after. Until such
// a pad is heard holding nothing (settleAfterHandoff()), for this long at
// most, its presses but its directions' are taken for ones held through the
// game: a Start that came in late would play the game again.
constexpr int kHandoffReportMs = 3000;

// Cabinet Lock's unlock buttons: at most four, held together for three
// seconds. A press of one of them waits this long for the rest before it
// acts. Chosen anew, the same held for two seconds is kept, and ten seconds
// with nothing held end the wait.
constexpr int kUnlockMax = 4;
constexpr int kUnlockHoldMs = 3000;
constexpr int kUnlockWaitMs = 300;
constexpr int kUnlockCaptureHoldMs = 2000;
constexpr int kUnlockCaptureIdleMs = InputManager::kUnlockCaptureSeconds * 1000;
// Planted in nativeVirtualKey of a key replayed after one held back for them
// (replayKey()), which eventFilter() lets go on then as the real key it was.
constexpr quint32 kReplayVirtualKey = 0x240F00E;
// MAME's coin key, which a pad's Coin is where the focus takes a coin
// (actOnPadPress()), pressed and let go as the input is (m_coinInputs).
constexpr int kCoinKey = Qt::Key_5;
// The keys' source among the inputs held (HeldInput), every keyboard's,
// and the mouse's buttons', from Qt or from its node.
QString keySource() {
    return QStringLiteral("keys");
}
QString mouseSource() {
    return QStringLiteral("mouse");
}

// SDL's GUID of a pad, as SDL writes it: what its key is made of
// (controllers::padKey()), and what a player's environment gives it.
QString padGuid(SDL_Joystick *joystick) {
    char guid[64] = {};
    SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joystick), guid, sizeof guid);
    return QString::fromLatin1(guid);
}

// Steam's virtual pad (Steam Input), which stands in for a real pad for the
// programs Steam starts, Gaming Mode's among them. By its GUID's vendor and
// product, Valve's virtual pad's: Steam can tell SDL which real pad each one
// stands in for (SteamVirtualGamepadInfo, SDL 2.30 on), and SDL then gives the
// virtual pad that pad's name, vendor and product, but leaves its GUID as it
// is. By its mapping's name too, as SDL called it before.
constexpr quint16 kValveVendor = 0x28de;
constexpr quint16 kSteamVirtualPad = 0x11ff;
bool hasSteamVirtualGuid(SDL_GameController *gc) {
    quint16 vendor = 0, product = 0;
    return controllers::guidVendorProduct(padGuid(SDL_GameControllerGetJoystick(gc)), &vendor, &product)
           && vendor == kValveVendor && product == kSteamVirtualPad;
}
bool isSteamVirtualPad(SDL_GameController *gc) {
    if (hasSteamVirtualGuid(gc))
        return true;
    const char *name = SDL_GameControllerName(gc);
    return name && qstrcmp(name, "Steam Virtual Gamepad") == 0;
}

// The real pad a virtual one stands in for, by vendor and product, as Steam
// tells SDL; false where it doesn't say (a Steam or an SDL older than that,
// or a system whose virtual pad SDL knows only by name).
bool standsInFor(SDL_GameController *gc, quint16 *vendor, quint16 *product) {
    if (!hasSteamVirtualGuid(gc))
        return false;
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
    *vendor = SDL_JoystickGetVendor(joystick);
    *product = SDL_JoystickGetProduct(joystick);
    return !(*vendor == kValveVendor && *product == kSteamVirtualPad) && (*vendor || *product);
}

// A pad's key (controllers::padKey()): of its GUID, or for Steam's virtual
// pad, of the real pad it stands in for, so that a pad is the same pad with
// Steam (Gaming Mode) and without (Desktop Mode): one key, one profile and
// one player's choice either way, rather than one key for every pad Steam
// stands in for.
QString padKeyOf(SDL_GameController *gc) {
    quint16 vendor = 0, product = 0;
    if (isSteamVirtualPad(gc) && standsInFor(gc, &vendor, &product))
        return controllers::padKey(QString::asprintf("00000000%02x%02x0000%02x%02x000000000000", vendor & 0xff,
                                                     vendor >> 8, product & 0xff, product >> 8));
    return controllers::padKey(padGuid(SDL_GameControllerGetJoystick(gc)));
}

// A pad's name: the device's own, not its mapping's, as SDL gives a pad
// without a vendor and a product the mapping of one like it, name and all, so
// the JAMMA board's P2 would be called P1. Steam's virtual pad that doesn't
// say which pad it stands in for by its mapping's ("Steam Virtual Gamepad"):
// its device's is the model name of another maker's pad with a number.
QString padName(SDL_GameController *gc) {
    quint16 vendor = 0, product = 0;
    const char *name = isSteamVirtualPad(gc) && !standsInFor(gc, &vendor, &product)
                           ? SDL_GameControllerName(gc)
                           : SDL_JoystickName(SDL_GameControllerGetJoystick(gc));
    if (!name || !*name)
        name = SDL_GameControllerName(gc);
    return name && *name ? QString::fromUtf8(name) : QStringLiteral("Gamepad");
}

// Qt reports both shift keys as Qt::Key_Shift; telling them apart takes the
// platform code. Linux keymaps (eglfs/evdev, X11, Wayland) report evdev's
// KEY_RIGHTSHIFT, with or without the X11-style +8 offset; macOS reports
// kVK_RightShift in the virtual key.
bool isRightShift(const QKeyEvent *ke) {
#ifdef Q_OS_MACOS
    return ke->nativeVirtualKey() == 0x3C;   // kVK_RightShift
#else
    const quint32 sc = ke->nativeScanCode();
    return sc == 54 || sc == 62;             // KEY_RIGHTSHIFT, +8 offset
#endif
}

// A key event's id, as the remaps and the waits for a press take it: Qt's
// key, but for one libinput's keymap has no symbol for (a key of 0, its scan
// code the evdev code plus 8: a remote's OK and Select, its colour keys), the
// id of a remote's button of that code, as a Consumer Control node's is. By
// the key alone every such key of a remote was one key, with no name, and
// the one bound to an action stood for them all.
int keyId(const QKeyEvent *ke) {
#ifdef Q_OS_LINUX
    if (ke->key() == 0) {
        const int code = int(ke->nativeScanCode()) - 8;
        if (code > 0)
            return kEvdevKeyBase + code;
    }
#endif
    return ke->key();
}

// A remote's OK that the views don't take for Return (by keyId()): keypad
// Enter, which most of them don't handle, the Select key, and the OK and
// Select keys libinput has no symbol for.
bool isRemoteOk(int id) {
    switch (id) {
    case Qt::Key_Enter:
    case Qt::Key_Select:
#ifdef Q_OS_LINUX
    case kEvdevKeyBase + KEY_OK:
    case kEvdevKeyBase + KEY_SELECT:
#endif
        return true;
    default:
        return false;
    }
}

// Keys that act once per press however long they are held (by keyId()):
// Back, Select and Play/Pause. Held, Qt repeats them; a repeated Back opens a
// screen and leaves it at once (the main menu's Settings), or opens a video's
// menu and closes it. A Bluetooth keyboard can make it happen without
// holding: a key whose release comes late, as its first press after it wakes
// may, looks held. Backspace still repeats, to delete in the on-screen
// keyboard.
bool isOneShotKey(int id) {
    if (isRemoteOk(id))
        return true;
    switch (id) {
    case Qt::Key_Escape:
    case Qt::Key_Back:
    case Qt::Key_Return:
    case Qt::Key_Space:
        return true;
    default:
        return false;
    }
}

#ifdef Q_OS_LINUX
// Whose a key event is, by the presses a KeySources was told of as they were
// read from the nodes: a press takes the latest of its key, a repeat or a
// release goes to the one holding it, and a release lets go of it.
QString whoseKey(controllers::KeySources &sources, const QKeyEvent *ke, qint64 now) {
    const quint32 sc = ke->nativeScanCode();
    if (ke->type() == QEvent::KeyRelease) {
        const QString device = sources.heldBy(sc);
        if (!ke->isAutoRepeat())
            sources.released(sc);
        return device;
    }
    return ke->isAutoRepeat() ? sources.heldBy(sc) : sources.takePress(sc, now);
}
#endif

// What a pad's input is called: input.cfg's label for the button, else its
// name in the pad's label style.
QString padLabel(const QHash<int, QString> &overrides, controllers::LabelStyle style,
                 const QString &token, int button) {
    const QString label = button >= 0 ? overrides.value(button) : QString();
    return label.isEmpty() ? controllers::inputLabel(style, token) : label;
}

// (pad, axis) as one key.
qint64 axisKey(SDL_JoystickID pad, int axis) {
    return (qint64(pad) << 8) | axis;
}

// Whether SDL hears a pad only through the reports it sends rather than by
// asking it what is held, so that it knows what is held only from the pad's
// next report: its HIDAPI driver's pads ('h', the GUID's driver byte), as a
// Retro-Bit's and the Switch and PlayStation pads, and Windows's Raw Input
// ('r'). Linux's evdev pads, as the JAMMA board's sticks, say it as they open.
bool reportsLate(SDL_Joystick *joystick) {
    const Uint8 driver = SDL_JoystickGetGUID(joystick).data[14];
    return driver == 'h' || driver == 'r';
}

// True when an editable text field (e.g. a QML TextInput/TextField) currently
// holds focus. Detected via the Qt::ImEnabled input-method query — the same
// signal virtual keyboards use to decide when to appear — so it doesn't depend
// on QML class names. Used to let Right Shift type shifted characters instead
// of acting as Back while the user is editing text.
bool textInputHasFocus() {
    QObject *fo = QGuiApplication::focusObject();
    if (!fo) return false;
    QInputMethodQueryEvent query(Qt::ImEnabled);
    QCoreApplication::sendEvent(fo, &query);
    return query.value(Qt::ImEnabled).toBool();
}
}

InputManager::InputManager(const QString &dataRoot, AppCore *appCore, QObject *parent)
    : QObject(parent)
    , m_appCore(appCore)
    , m_dataRoot(dataRoot)
{
    m_repeatDelayTimer.setSingleShot(true);
    m_repeatDelayTimer.setInterval(kRepeatDelayMs);
    m_repeatTimer.setInterval(kRepeatIntervalMs);
    connect(&m_pollTimer,        &QTimer::timeout, this, &InputManager::pollSdl);
    connect(&m_repeatDelayTimer, &QTimer::timeout, this, &InputManager::onRepeatDelayElapsed);
    connect(&m_repeatTimer,      &QTimer::timeout, this, &InputManager::onRepeatTick);
    m_clock.start();

    // Cabinet Lock (captureUnlockButtons()).
    m_unlockTimer.setSingleShot(true);
    m_unlockTimer.setInterval(kUnlockHoldMs);
    connect(&m_unlockTimer, &QTimer::timeout, this, &InputManager::unlockHeldOut);
    m_heldBackTimer.setSingleShot(true);
    m_heldBackTimer.setInterval(kUnlockWaitMs);
    connect(&m_heldBackTimer, &QTimer::timeout, this, &InputManager::flushHeldBack);
    m_captureHoldTimer.setSingleShot(true);
    m_captureHoldTimer.setInterval(kUnlockCaptureHoldMs);
    connect(&m_captureHoldTimer, &QTimer::timeout, this, [this] {
        QVariantList kept;
        for (const auto &held : std::as_const(m_captureHeld))
            kept << QVariantMap{ { QStringLiteral("input"), held.first }, { QStringLiteral("name"), held.second } };
        // Not kept (a full card): the page says so, the old ones stay.
        const bool saved = m_appCore && m_appCore->save_setting(QString(), QStringLiteral("unlock_buttons"), kept);
        endUnlockCapture(saved, !saved);
    });
    m_captureIdleTimer.setSingleShot(true);
    m_captureIdleTimer.setInterval(kUnlockCaptureIdleMs);
    connect(&m_captureIdleTimer, &QTimer::timeout, this, [this] { endUnlockCapture(false); });
    // A page's wait for a press (captureController()).
    m_captureStopTimer.setSingleShot(true);
    connect(&m_captureStopTimer, &QTimer::timeout, this, &InputManager::captureHeldOut);

    loadProfiles();
    loadPlayers();
    loadUnlock();
    rebuildMapping();
    initSdl();

    loadKeyRemap();
    if (m_appCore)
        connect(m_appCore, &AppCore::appSettingChanged, this, &InputManager::onAppSettingChanged);

    // The JAMMA sticks' button test (watchJammaPins()).
    m_jammaPins = new JammaPins(this);
    connect(m_jammaPins, &JammaPins::pinChanged, this, &InputManager::jammaPinChanged);
    connect(m_jammaPins, &JammaPins::failed, this, &InputManager::jammaPinsFailed);

#ifdef Q_OS_LINUX
    // Keyboards and remotes, as they come and go: a Bluetooth keyboard makes
    // its node when it connects, and udev gives it to the input group a moment
    // later.
    m_nodeScanTimer.setSingleShot(true);
    connect(&m_nodeScanTimer, &QTimer::timeout, this, &InputManager::scanNodes);
    connect(&m_nodeWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        watchNodes();
        m_nodeRetries = 0;
        m_nodeScanTimer.start(300);
    });
    watchNodes();
    scanNodes();
#endif

    // Watch the data dir so input.cfg can appear later and so replace-on-save
    // editors are caught, and the file itself for one saved in place (nano,
    // `echo >>`, an SFTP upload); the mtime check filters unrelated writes
    // (e.g. config.json saves land in the same dir).
    m_cfgLastModified = QFileInfo(m_dataRoot + "/input.cfg").lastModified();
    m_watcher.addPath(m_dataRoot);
    watchCfg();
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &InputManager::onCfgMaybeChanged);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &InputManager::onCfgMaybeChanged);

    // App-wide filter: any real key press marks the keyboard as the active device.
    QCoreApplication::instance()->installEventFilter(this);
}

InputManager::~InputManager() {
    m_heldInputs.clear();   // nothing to let go of on the way out (closeNode())
    for (SDL_GameController *gc : std::as_const(m_controllers))
        SDL_GameControllerClose(gc);
    m_controllers.clear();
    if (m_sdlReady)
        SDL_Quit();
#ifdef Q_OS_LINUX
    const QList<Node *> nodes = m_nodes;
    for (Node *node : nodes)
        closeNode(node);
#endif
}

void InputManager::setTargetWindow(QQuickWindow *window) {
    m_window = window;
    m_replayDevices.clear();
}

// ── SDL lifecycle ─────────────────────────────────────────────────────────────

void InputManager::initSdl() {
    // Keep receiving controller events while another window (mpv fullscreen)
    // has OS focus, and don't let SDL steal SIGINT/SIGTERM from Qt.
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // Force positional button semantics on Nintendo-type pads (default is
    // label-based there): "a" always means the SOUTH position, on every pad.
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");

#ifdef Q_OS_WIN
    // The app's main() is its own, not SDL2main's (SDL_MAIN_HANDLED).
    SDL_SetMainReady();
#endif
    // Game-controller subsystem only: no video, so this works headless (EGLFS).
    if (SDL_Init(SDL_INIT_GAMECONTROLLER) != 0) {
        qWarning("[input] SDL init failed: %s — gamepad support disabled", SDL_GetError());
        return;
    }
    m_sdlReady = true;
    {
        // sdl2-compat (SDL 2 on SDL 3) reports a patch version of 50 or more.
        SDL_version version;
        SDL_GetVersion(&version);
        const bool onSdl3 = version.major == 2 && version.patch >= 50;
        controllers::setSdl2OnSdl3(onSdl3);
        qInfo("[input] SDL %d.%d.%d%s", version.major, version.minor, version.patch,
              onSdl3 ? " (sdl2-compat, on SDL 3)" : "");
    }

    const QString dbPath = m_dataRoot + "/gamecontrollerdb.txt";
    if (QFile::exists(dbPath)) {
        // The pads SDL didn't take for game controllers as it started.
        QList<int> unmapped;
        for (int i = 0, n = SDL_NumJoysticks(); i < n; ++i) {
            if (!SDL_IsGameController(i))
                unmapped << i;
        }
        int added = SDL_GameControllerAddMappingsFromFile(dbPath.toUtf8().constData());
        if (added >= 0)
            qInfo("[input] loaded %d controller mappings from gamecontrollerdb.txt", added);
        else
            qWarning("[input] could not parse gamecontrollerdb.txt: %s", SDL_GetError());
        // Those the file makes game controllers are opened here: SDL
        // announces a pad as it starts (below) or as it is plugged in, not
        // one a mapping added after makes a game controller, which did
        // nothing until it was plugged in again.
        for (int i : std::as_const(unmapped)) {
            if (SDL_IsGameController(i))
                openController(i);
        }
    }

    // SDL emits CONTROLLERDEVICEADDED for already-connected pads on init,
    // so the poll loop handles initial enumeration and hotplug identically.
    m_pollTimer.start(pollInterval());
    qInfo("[input] SDL game-controller subsystem ready");
}

void InputManager::pollSdl() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        switch (e.type) {
        case SDL_CONTROLLERDEVICEADDED:   openController(e.cdevice.which);  break;
        case SDL_CONTROLLERDEVICEREMOVED: closeController(e.cdevice.which); break;
        case SDL_CONTROLLERBUTTONDOWN:
            handleButton(e.cbutton.which, e.cbutton.button, true);
            settleAfterHandoff(e.cbutton.which);
            break;
        case SDL_CONTROLLERBUTTONUP:
            handleButton(e.cbutton.which, e.cbutton.button, false);
            settleAfterHandoff(e.cbutton.which);
            break;
        case SDL_CONTROLLERAXISMOTION:
            handleAxis(e.caxis.which, e.caxis.axis, e.caxis.value);
            settleAfterHandoff(e.caxis.which);
            break;
        default: break;
        }
    }
}

int InputManager::pollInterval() const {
    return m_controllers.isEmpty() ? kIdlePollMs : kPadPollMs;
}

// A pad connected, or the last one gone: the poll at its rate from now on.
// Not started by it while the pads are let go of for a game.
void InputManager::followPadsInPoll() {
    if (m_pollTimer.isActive() && m_pollTimer.interval() != pollInterval())
        m_pollTimer.start(pollInterval());
}

void InputManager::openController(int deviceIndex) {
    // Open already: opened at start for its mapping, and announced too.
    if (m_controllers.contains(SDL_JoystickGetDeviceInstanceID(deviceIndex)))
        return;
    SDL_GameController *gc = SDL_GameControllerOpen(deviceIndex);
    if (!gc) {
        qWarning("[input] could not open controller %d: %s", deviceIndex, SDL_GetError());
        return;
    }
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
    const QString name = padName(gc);
    if (controllers::looksLikeUsbAudioHid(name)) {
        qInfo("[input] ignoring USB sound card HID as a controller: %s", qPrintable(name));
        SDL_GameControllerClose(gc);
        return;
    }
    SDL_JoystickID id = SDL_JoystickInstanceID(joystick);
    m_controllers.insert(id, gc);
    adoptLegacyJammaKey(id);
    // Its key, by what of its GUID stays the same from one connection to the
    // next, or the same pad's over another connection (sharedPadKey()).
    const QString guid = padGuid(joystick);
    const QString own = padKeyOf(gc);
    m_padKeys.insert(id, controllers::sharedPadKey(own, name, m_profiles));
    rebuildPad(id);
    logPadAdded(id, guid, own);
    followPadsInPoll();
    recomputeSuppressedDevices();
    updatePlayers();
    emit controllersChanged();
}

void InputManager::closeController(SDL_JoystickID instanceId) {
    SDL_GameController *gc = m_controllers.take(instanceId);
    if (!gc)
        return;
    // By its own name, as it was added (rebuildPad()).
    qInfo("[input] controller removed: %s", qPrintable(m_pads.value(instanceId).name));
    SDL_GameControllerClose(gc);
    m_pads.remove(instanceId);
    m_padKeys.remove(instanceId);
    m_lateAfterHandoff.remove(instanceId);
    followPadsInPoll();

    letGoOfPad(instanceId);
    recomputeSuppressedDevices();   // built-in may have unplugged → unsuppress
    if (m_lastActiveController == instanceId) {
        m_lastActiveController = -1;
        updateHints();
    }
    updatePlayers();
    emit controllersChanged();
}

void InputManager::releaseJoysticksForHandoff() {
    if (!m_sdlReady)
        return;
    // Cancel a reclaim still waiting from the last hand-off (a new game
    // started before the deferred reopen ran): the pads, still released,
    // would otherwise be opened again under the game that is starting.
    ++m_joystickHandoffEpoch;
    if (m_joysticksReleasedForHandoff)
        return;
    m_joysticksReleasedForHandoff = true;
    m_pollTimer.stop();

    // Let go of held buttons before close so reclaim does not leave stuck keys.
    const QList<SDL_JoystickID> ids = m_controllers.keys();
    for (SDL_JoystickID id : ids)
        letGoOfPad(id);

    for (SDL_GameController *gc : std::as_const(m_controllers))
        SDL_GameControllerClose(gc);
    m_controllers.clear();
    m_pads.clear();
    m_axisState.clear();
    m_lateAfterHandoff.clear();
    m_playerPads = QList<SDL_JoystickID>(controllers::kPlayers, -1);
    m_lastActiveController = -1;
    // Drain SDL's REMOVED events for the closes above so reclaim does not
    // treat them as real unplugs after it re-opens.
    SDL_Event e;
    while (SDL_PollEvent(&e)) { }

    // Do not call updatePlayers(): controllers::playerVariables() and
    // padMappings() stay as they were so ScriptLauncher / Arcade can hand
    // the child the same OSDOS_PLAYER* env and SDL_GAMECONTROLLERCONFIG.
    recomputeSuppressedDevices();
    updateHints();
    emit controllersChanged();
    qInfo("[input] joysticks released for display hand-off");
}

void InputManager::reclaimJoysticksAfterHandoff() {
    if (!m_sdlReady || !m_joysticksReleasedForHandoff)
        return;
    // Defer past DisplayHandoff::doRestore and past Coin+Start still held
    // from quitting MAME / RetroArch, so those presses are not delivered to
    // the menus the moment the pads reopen (which froze the UI on a Pi 5).
    const quint64 epoch = m_joystickHandoffEpoch;
    QTimer::singleShot(200, this, [this, epoch] {
        if (epoch != m_joystickHandoffEpoch || !m_joysticksReleasedForHandoff)
            return;
        finishReclaimJoysticks();
    });
}

void InputManager::finishReclaimJoysticks() {
    if (!m_sdlReady || !m_joysticksReleasedForHandoff)
        return;
    m_joysticksReleasedForHandoff = false;

    SDL_Event e;
    while (SDL_PollEvent(&e)) { }

    QElapsedTimer opening;
    opening.start();
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i) {
        if (SDL_IsGameController(i))
            openController(i);
    }
    // What is still held down (the Coin and Start that quit the game) comes
    // in as presses once each pad says so, an evdev pad's at once and one
    // that reports late with its next report: neither they nor their
    // releases reach the menus (heldThroughGame()).
    const qint64 now = m_clock.elapsed();
    m_handoffSettleEnds = now + kHandoffSettleMs;
    for (auto it = m_controllers.cbegin(); it != m_controllers.cend(); ++it) {
        if (m_padsReportLate || reportsLate(SDL_GameControllerGetJoystick(it.value())))
            m_lateAfterHandoff.insert(it.key(), now + kHandoffReportMs);
    }
    // The players anew, even with no pad there now: one that went away during
    // the game would stay a player's, as the last open or close left it.
    updatePlayers();
    m_pollTimer.start(pollInterval());
    qInfo("[input] joysticks reclaimed after display hand-off: %d opened in %lld ms, %d reporting late",
          int(m_controllers.size()), qint64(opening.elapsed()), int(m_lateAfterHandoff.size()));
}

// Whether a pad's press as the pads open again after a game is one held
// through it (the Coin and Start that quit it): any in the first moment, and
// on a pad that reports late any but a direction until it is heard holding
// nothing (settleAfterHandoff()) or kHandoffReportMs have gone by. Said in the
// journal, as a press the menus never see.
bool InputManager::heldThroughGame(SDL_JoystickID which, Action a, const QString &input) {
    const qint64 now = m_clock.elapsed();
    if (now >= m_handoffSettleEnds) {
        const auto late = m_lateAfterHandoff.constFind(which);
        if (late == m_lateAfterHandoff.constEnd())
            return false;
        if (now >= *late) {
            m_lateAfterHandoff.erase(late);
            return false;
        }
        if (isDirectional(a))
            return false;
    }
    qInfo("[input] %s: %s held through the game, %lld ms after the pads opened again: not taken",
          qPrintable(m_pads.value(which).name), qPrintable(input), now - m_handoffSettleEnds + kHandoffSettleMs);
    return true;
}

// A pad that reports late, heard holding nothing since the pads opened again
// after a game (no button down, nothing of it held, taken for held through
// the game or not, no stick or trigger off its rest): what it presses now is
// its player's.
void InputManager::settleAfterHandoff(SDL_JoystickID which) {
    if (!m_lateAfterHandoff.contains(which))
        return;
    SDL_GameController *gc = m_controllers.value(which, nullptr);
    if (!gc)
        return;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) {
        if (SDL_GameControllerGetButton(gc, SDL_GameControllerButton(b)))
            return;
    }
    // Not by SDL's state alone: a press it has seen let go of may still be
    // to come in, after one taken for held.
    const QString source = padSource(which);
    const auto ofPad = [&source](const HeldInput &input) { return input.first == source; };
    if (std::any_of(m_heldThroughHandoff.cbegin(), m_heldThroughHandoff.cend(), ofPad)
        || std::any_of(m_coinInputs.cbegin(), m_coinInputs.cend(), ofPad))
        return;
    for (auto it = m_heldInputs.cbegin(); it != m_heldInputs.cend(); ++it) {
        if (ofPad(it.key()))
            return;
    }
    for (auto it = m_axisState.cbegin(); it != m_axisState.cend(); ++it) {
        if ((it.key() >> 8) == which)
            return;
    }
    m_lateAfterHandoff.remove(which);
}

// ── Mapping ───────────────────────────────────────────────────────────────────

void InputManager::rebuildMapping() {
    loadDefaultMapping();
    loadUserMapping();
    rebuildPads();
    updateHints();
}

// Each pad's map: the shared one, its profile's bindings over it, and the
// labels it shows. Auto labels follow what the pad says it is (sdlType, its
// SDL_GameControllerType); the JAMMA board's sticks (osdos-jamma) are an
// arcade's. Also for a pad that isn't connected, to show its page.
InputManager::Pad InputManager::padFor(const QString &key, const QString &name, int sdlType) const {
    Pad pad;
    pad.key = key;
    pad.name = name;
    pad.arcade = controllers::isJammaStick(name);
    pad.buttons = m_buttonMap;
    pad.axes = m_axisMap;
    // A cabinet's buttons 5 and 6 are a pad's shoulders, which go left and
    // right by default: on its panel they are buttons like the rest, and
    // the joystick goes left and right. input.cfg's own lines for them hold.
    if (pad.arcade) {
        for (const int shoulder : { SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER }) {
            if (!m_cfgButtons.contains(shoulder))
                pad.buttons.remove(shoulder);
        }
    }

    const controllers::Profile profile = m_profiles.value(key);
    for (auto it = profile.bindings.cbegin(); it != profile.bindings.cend(); ++it) {
        bool ok = false;
        const Action action = controllers::actionFromName(it.value(), &ok);
        int button = -1, axis = -1, sign = 0;
        if (!ok || !parsePadInput(it.key(), &button, &axis, &sign))
            continue;
        if (sign != 0) {
            auto pair = pad.axes.value(axis, { Action::None, Action::None });
            (sign < 0 ? pair.first : pair.second) = action;
            pad.axes[axis] = pair;
        } else {
            pad.buttons[button] = action;
        }
    }

    pad.labels = profile.labels;
    if (pad.labels == controllers::LabelStyle::Auto) {
        const auto type = SDL_GameControllerType(sdlType);
        bool nintendo = type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO;
#if SDL_VERSION_ATLEAST(2, 24, 0)
        nintendo = nintendo
                || type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_LEFT
                || type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT
                || type == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
#endif
        const bool playstation = type == SDL_CONTROLLER_TYPE_PS3 || type == SDL_CONTROLLER_TYPE_PS4
                              || type == SDL_CONTROLLER_TYPE_PS5;
        pad.labels = pad.arcade ? controllers::LabelStyle::Numbers
                   : nintendo ? controllers::LabelStyle::ARight
                   : playstation ? controllers::LabelStyle::Shapes
                   : controllers::LabelStyle::ABelow;
    }
    return pad;
}

// A pad's map by its key: a connected one's own, else what it would be.
InputManager::Pad InputManager::padOf(const QString &key, const QString &name) const {
    const auto live = livePad(key);
    return live != m_pads.cend() ? *live : padFor(key, name, m_seenAs.value(key).sdlType);
}

// The JAMMA board's player a stick of its is (osdos-jamma names them "OSD/OS
// JAMMA P1" and "OSD/OS JAMMA P2"), or 0.
int InputManager::jammaPlayer(const Pad &pad) {
    if (!pad.arcade)
        return 0;
    return pad.name.endsWith(QLatin1String("P1")) ? 1 : pad.name.endsWith(QLatin1String("P2")) ? 2 : 0;
}

// A pad's input as its profile and controllerInputCaptured() name it: a
// button ("a", "dpup"), or an axis with its direction ("leftx-",
// "righttrigger+"). False for neither.
bool InputManager::parsePadInput(const QString &token, int *button, int *axis, int *sign) {
    QString name = token;
    *sign = name.endsWith('+') ? +1 : name.endsWith('-') ? -1 : 0;
    if (*sign == 0) {
        *button = buttonFromToken(name);
        return *button >= 0;
    }
    name.chop(1);
    *axis = SDL_GameControllerGetAxisFromString(name.toUtf8().constData());
    return *axis != SDL_CONTROLLER_AXIS_INVALID;
}

InputManager::Action InputManager::padInputAction(const Pad &pad, const QString &input) {
    int button = -1, axis = -1, sign = 0;
    if (!parsePadInput(input, &button, &axis, &sign))
        return Action::None;
    if (sign == 0)
        return pad.buttons.value(button, Action::None);
    const auto pair = pad.axes.value(axis, { Action::None, Action::None });
    return sign < 0 ? pair.first : pair.second;
}

// How many of the inputs a connected pad has do this.
int InputManager::padInputsFor(SDL_JoystickID id, Action a) const {
    return int(padTokensFor(m_pads.value(id), m_controllers.value(id, nullptr), a).size());
}

QStringList InputManager::padTokensFor(const Pad &pad, SDL_GameController *gc, Action a) {
    QStringList tokens;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) {
        if (pad.buttons.value(b, Action::None) == a
            && (!gc || SDL_GameControllerHasButton(gc, SDL_GameControllerButton(b))))
            tokens << buttonToken(b);
    }
    for (int axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; ++axis) {
        if (gc && !SDL_GameControllerHasAxis(gc, SDL_GameControllerAxis(axis)))
            continue;
        const auto pair = pad.axes.value(axis, { Action::None, Action::None });
        if (pair.first == a)
            tokens << axisToken(axis, -1);
        if (pair.second == a)
            tokens << axisToken(axis, +1);
    }
    return tokens;
}

InputManager::LivePad InputManager::livePad(const QString &key) const {
    for (auto it = m_pads.cbegin(); it != m_pads.cend(); ++it) {
        if (it->key == key && !m_suppressedDevices.contains(it.key()))
            return it;
    }
    return m_pads.cend();
}

SDL_JoystickID InputManager::padIdOf(const QString &key) const {
    const auto live = livePad(key);
    return live != m_pads.cend() ? live.key() : -1;
}

void InputManager::rebuildPad(SDL_JoystickID id) {
    SDL_GameController *gc = m_controllers.value(id, nullptr);
    if (!gc)
        return;
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
    const int type = SDL_GameControllerGetType(gc);
    Pad pad = padFor(m_padKeys.value(id, padKeyOf(gc)), padName(gc), type);
    m_seenAs.insert(pad.key, { pad.name, pad.arcade ? QStringLiteral("arcade") : QStringLiteral("gamepad"), type });
    const controllers::PadShape shape = padShape(gc);
    m_seenShapes.insert(pad.key, shape);
    // Its Arcade Buttons' Coin, by what it has (Auto's is Back in both rows).
    if (arcadeLayoutOf(pad.key) != QLatin1String("default"))
        pad.coin = controllers::arcadeActing(arcadeRowOf(pad.key), shape).value(controllers::kArcadeCoin);
    pad.guid = padGuid(joystick);
#if SDL_VERSION_ATLEAST(2, 24, 0)
    if (const char *path = SDL_JoystickPath(joystick))
        pad.path = QString::fromUtf8(path);
#endif
    m_pads.insert(id, pad);
}

// A JAMMA stick of an osdos-jamma that gives it a vendor and a product has
// another key than it had (controllers::legacyJammaKey()): its own settings,
// and a player's choice of it, go to its key now, so that nothing of the
// stick's is lost and no player is left waiting for a stick that won't come.
void InputManager::adoptLegacyJammaKey(SDL_JoystickID id) {
    SDL_GameController *gc = m_controllers.value(id, nullptr);
    if (!gc)
        return;
    SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
    const QString name = QString::fromUtf8(SDL_JoystickName(joystick));
    if (!controllers::isJammaStick(name))
        return;
    const QString guid = padGuid(joystick);
    const QString key = controllers::padKey(guid);
    const QString legacy = controllers::legacyJammaKey(guid, name);
    if (legacy.isEmpty() || legacy == key)
        return;
    // Its settings under its key already (made since) are the ones it keeps.
    const bool profile = m_profiles.contains(legacy);
    if (profile) {
        const controllers::Profile old = m_profiles.take(legacy);
        if (!m_profiles.contains(key))
            m_profiles.insert(key, old);
        m_seenAs.remove(legacy);
    }
    bool player = false;
    for (QString &chosen : m_playerKeys) {
        if (chosen == legacy) {
            chosen = key;
            player = true;
        }
    }
    if (profile || player)
        qInfo("[input] %s's settings follow it to its new key", qPrintable(name));
    if (profile)
        saveProfiles();
    if (player)
        savePlayers();
}

// The line a pad that connects is logged with, which says what its settings
// are found by: its name, its key, SDL's GUID for it, where its settings came
// from, and the layout its games get.
void InputManager::logPadAdded(SDL_JoystickID id, const QString &guid, const QString &ownKey) const {
    const Pad pad = m_pads.value(id);
    QString settings;
    if (!m_profiles.contains(pad.key))
        settings = QStringLiteral("no settings saved for it");
    else if (pad.key != ownKey)
        settings = QStringLiteral("settings of the same pad over another connection");
    else if (m_profileFrom.contains(pad.key))
        settings = QStringLiteral("settings saved under its earlier key %1").arg(m_profileFrom.value(pad.key));
    else
        settings = QStringLiteral("settings found");
    const QString layout = arcadeLayoutOf(pad.key);
    const QString chosen = m_profiles.value(pad.key).arcadeLayout.isEmpty() ? QStringLiteral(", none chosen")
                                                                             : QStringLiteral(", chosen");
    qInfo("[input] controller added: %s (%s), SDL GUID %s: %s; Game Buttons %s%s",
          qPrintable(pad.name), qPrintable(pad.key), qPrintable(guid), qPrintable(settings),
          qPrintable(controllers::arcadeLayoutTitle(layout)), qPrintable(chosen));
}

void InputManager::rebuildPads() {
    for (auto it = m_controllers.cbegin(); it != m_controllers.cend(); ++it)
        rebuildPad(it.key());
}

QString InputManager::buttonToken(int button) {
    const char *name = SDL_GameControllerGetStringForButton(SDL_GameControllerButton(button));
    return name ? QString::fromLatin1(name) : QString();
}

QString InputManager::axisToken(int axis, int sign) {
    const char *name = SDL_GameControllerGetStringForAxis(SDL_GameControllerAxis(axis));
    return name ? QString::fromLatin1(name) + (sign < 0 ? QLatin1Char('-') : QLatin1Char('+')) : QString();
}

void InputManager::loadDefaultMapping() {
    m_buttonMap.clear();
    m_axisMap.clear();
    m_labelOverrides.clear();
    m_cfgButtons.clear();
    m_buttonMap[SDL_CONTROLLER_BUTTON_DPAD_UP]       = Action::Up;
    m_buttonMap[SDL_CONTROLLER_BUTTON_DPAD_DOWN]     = Action::Down;
    m_buttonMap[SDL_CONTROLLER_BUTTON_DPAD_LEFT]     = Action::Left;
    m_buttonMap[SDL_CONTROLLER_BUTTON_DPAD_RIGHT]    = Action::Right;
    m_buttonMap[SDL_CONTROLLER_BUTTON_A]             = Action::Select;
    m_buttonMap[SDL_CONTROLLER_BUTTON_B]             = Action::Back;
    m_buttonMap[SDL_CONTROLLER_BUTTON_BACK]          = Action::Back;
    m_buttonMap[SDL_CONTROLLER_BUTTON_START]         = Action::PlayPause;
    m_buttonMap[SDL_CONTROLLER_BUTTON_LEFTSHOULDER]  = Action::Left;
    m_buttonMap[SDL_CONTROLLER_BUTTON_RIGHTSHOULDER] = Action::Right;
    m_axisMap[SDL_CONTROLLER_AXIS_LEFTX] = { Action::Left, Action::Right };
    m_axisMap[SDL_CONTROLLER_AXIS_LEFTY] = { Action::Up,   Action::Down  };
}

// What a key does when nothing is bound to it (by keyId()): the views' own
// keys, a remote's OK and Select keys (isRemoteOk()), and a mouse's left and
// right buttons, Select / OK and Back: an air-mouse remote's OK is a left
// click while its pointer is on, and on a desktop a mouse works the menus
// the same way, the selection following its pointer (Main.qml).
InputManager::Action InputManager::defaultKeyAction(int id) const {
    switch (id) {
    case Qt::Key_Up:        return Action::Up;
    case Qt::Key_Down:      return Action::Down;
    case Qt::Key_Left:      return Action::Left;
    case Qt::Key_Right:     return Action::Right;
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Select:    return Action::Select;
    case Qt::Key_Escape:
    case Qt::Key_Backspace:
    case Qt::Key_Back:      return Action::Back;
    case Qt::Key_Space:     return Action::PlayPause;
#ifdef Q_OS_LINUX
    case kEvdevKeyBase + KEY_OK:
    case kEvdevKeyBase + KEY_SELECT: return Action::Select;
#endif
    case kMouseButtonBase + int(Qt::LeftButton):  return Action::Select;
    case kMouseButtonBase + int(Qt::RightButton): return Action::Back;
    default:                return Action::None;
    }
}

// What a key does when nothing is bound to it, as defaultKeyAction() says,
// and for a Consumer Control node's button what Qt's copy of it does in the
// views, which readNode() leaves it to: a remote's Back, its arrows and its
// Enter where they come from that node.
InputManager::Action InputManager::standingAction(int id) const {
    const Action a = defaultKeyAction(id);
#ifdef Q_OS_LINUX
    if (a == Action::None && id > kEvdevKeyBase && id < kMouseButtonBase) {
        switch (id - kEvdevKeyBase) {
        case KEY_UP:        return Action::Up;
        case KEY_DOWN:      return Action::Down;
        case KEY_LEFT:      return Action::Left;
        case KEY_RIGHT:     return Action::Right;
        case KEY_ENTER:
        case KEY_KPENTER:   return Action::Select;
        case KEY_ESC:
        case KEY_BACKSPACE:
        case KEY_BACK:      return Action::Back;
        case KEY_SPACE:     return Action::PlayPause;
        default:            break;
        }
    }
#endif
    return a;
}

// What a keyboard's or a remote's key does on it, as eventFilter() and
// readNode() go: its own extra key's action, then the shared remap's, then
// the views' own (none for a button readNode() leaves to Qt's copy of it).
InputManager::Action InputManager::keyActionOn(const QString &key, int id) const {
    Action a = key.isEmpty() ? Action::None : profileAction(key, QString::number(id));
    if (a == Action::None)
        a = m_keyRemap.value(id, Action::None);
    return a != Action::None ? a : defaultKeyAction(id);
}

// The same as the pages say it, a button left to Qt's copy of it included.
InputManager::Action InputManager::keyDoes(const QString &key, int id) const {
    const Action a = keyActionOn(key, id);
    return a != Action::None ? a : standingAction(id);
}

QVariantMap InputManager::captureOutcome(const QString &outcome, Action does) {
    const QString name = controllers::actionName(does);
    return QVariantMap{ { QStringLiteral("outcome"), outcome }, { QStringLiteral("action"), name },
                        { QStringLiteral("label"), controllers::actionLabel(name) } };
}

QString InputManager::allKeys() {
    return QStringLiteral("kbd-all");
}

QList<int> InputManager::extraKeysFor(const QString &key, Action a) const {
    QList<int> ids;
    if (key == allKeys()) {
        for (auto it = m_keyRemap.cbegin(); it != m_keyRemap.cend(); ++it) {
            if (it.value() == a)
                ids << it.key();
        }
    } else {
        const controllers::Profile profile = m_profiles.value(key);
        for (auto it = profile.bindings.cbegin(); it != profile.bindings.cend(); ++it) {
            if (it.value() == controllers::actionName(a))
                ids << it.key().toInt();
        }
    }
    std::sort(ids.begin(), ids.end(), [this](int x, int y) {
        const int byName = keyDisplayName(x).compare(keyDisplayName(y), Qt::CaseInsensitive);
        return byName != 0 ? byName < 0 : x < y;
    });
    return ids;
}

bool InputManager::canLoseKey(const QString &key, int id, Action a) const {
    if (!essentialAction(a))
        return true;
    if (key != allKeys() && m_seenAs.value(key).kind == QLatin1String("keyboard"))
        return true;
    const auto last = m_lastActionBy.constFind(int(a));
    return last != m_lastActionBy.constEnd() && *last != id;
}

QVariantMap InputManager::keyCapture(const QString &key, int id, const QString &action) const {
    const bool all = key.isEmpty() || key == allKeys();
    // All Keyboards & Remotes' wait: what the key does on the controller that
    // pressed it, the one used last (readNode() and eventFilter() note it).
    const Action does = keyDoes(all ? m_activeController : key, id);
    if (does == Action::Back)
        return captureOutcome(QStringLiteral("cancel"), does);
    if (standingAction(id) != Action::None || (does != Action::None && controllers::actionName(does) == action))
        return captureOutcome(QStringLiteral("already"), does);
    const bool own = all ? m_keyRemap.contains(id) : m_profiles.value(key).bindings.contains(QString::number(id));
    if (action == QLatin1String("none") && !own)
        return captureOutcome(QStringLiteral("other"), does);
    // An extra key that is the Select / OK, Up or Down the menus are worked
    // with stays it.
    if (!canLoseKey(all ? allKeys() : key, id, does))
        return captureOutcome(QStringLiteral("only"), does);
    return captureOutcome(QStringLiteral("set"), does);
}

// Button names are POSITIONAL (Xbox reference layout): "a" is always the
// south face button regardless of what's printed on the pad. The positional
// aliases south/east/west/north and the long SDL_CONTROLLER_BUTTON_* forms
// (including SDL3-style SOUTH/EAST/…) resolve to the same buttons.
// Returns the SDL button, or -1 if the token isn't a button.
int InputManager::buttonFromToken(const QString &token) {
    QString name = token.toLower();
    name.remove(QStringLiteral("sdl_controller_button_"));
    if (name == "south")      name = QStringLiteral("a");
    else if (name == "east")  name = QStringLiteral("b");
    else if (name == "west")  name = QStringLiteral("x");
    else if (name == "north") name = QStringLiteral("y");
    const SDL_GameControllerButton button =
        SDL_GameControllerGetButtonFromString(name.toUtf8().constData());
    return button == SDL_CONTROLLER_BUTTON_INVALID ? -1 : int(button);
}

// $DATA_ROOT/input.cfg — case-insensitive, # comments, merged over defaults,
// bad lines skipped with a warning. Two line forms:
//   <input> <action>   bind a button/axis ("a", "south", "dpup", "lefty-"…)
//   label <button> <text>   override the footer label for a button
void InputManager::loadUserMapping() {
    QFile f(m_dataRoot + "/input.cfg");
    if (!f.exists())
        return;
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning("[input] could not read input.cfg: %s", qPrintable(f.errorString()));
        return;
    }

    QTextStream in(&f);
    int lineNo = 0, applied = 0;
    while (!in.atEnd()) {
        QString line = in.readLine();
        ++lineNo;
        int hash = line.indexOf('#');
        if (hash >= 0)
            line.truncate(hash);
        line = line.simplified();   // not lowercased: label text keeps its case
        if (line.isEmpty())
            continue;

        const QStringList parts = line.split(' ');

        if (parts[0].compare(QStringLiteral("label"), Qt::CaseInsensitive) == 0) {
            if (parts.size() != 3) {
                qWarning("[input] input.cfg line %d ignored (expected \"label <button> <text>\"): %s",
                         lineNo, qPrintable(line));
                continue;
            }
            const int button = buttonFromToken(parts[1]);
            if (button < 0) {
                qWarning("[input] input.cfg line %d ignored (unknown button \"%s\")",
                         lineNo, qPrintable(parts[1]));
                continue;
            }
            m_labelOverrides[button] = parts[2];
            ++applied;
            continue;
        }

        if (parts.size() != 2) {
            qWarning("[input] input.cfg line %d ignored (expected \"<input> <action>\"): %s",
                     lineNo, qPrintable(line));
            continue;
        }

        bool actionOk = false;
        const Action action = controllers::actionFromName(parts[1].toLower(), &actionOk);
        if (!actionOk) {
            qWarning("[input] input.cfg line %d ignored (unknown action \"%s\")",
                     lineNo, qPrintable(parts[1]));
            continue;
        }

        QString input = parts[0].toLower();
        input.remove(QStringLiteral("sdl_controller_axis_"));

        // Axis bindings carry a direction suffix (lefty-, triggerright+).
        int axisSign = 0;
        if (input.endsWith('+')) { axisSign = +1; input.chop(1); }
        else if (input.endsWith('-')) { axisSign = -1; input.chop(1); }

        // Accept the enum-style trigger names alongside SDL's string names.
        if (input == "triggerleft")  input = "lefttrigger";
        if (input == "triggerright") input = "righttrigger";

        if (axisSign != 0) {
            SDL_GameControllerAxis axis =
                SDL_GameControllerGetAxisFromString(input.toUtf8().constData());
            if (axis == SDL_CONTROLLER_AXIS_INVALID) {
                qWarning("[input] input.cfg line %d ignored (unknown axis \"%s\")",
                         lineNo, qPrintable(parts[0]));
                continue;
            }
            auto pair = m_axisMap.value(axis, { Action::None, Action::None });
            (axisSign < 0 ? pair.first : pair.second) = action;
            m_axisMap[axis] = pair;
        } else {
            const int button = buttonFromToken(input);
            if (button < 0) {
                qWarning("[input] input.cfg line %d ignored (unknown input \"%s\")",
                         lineNo, qPrintable(parts[0]));
                continue;
            }
            m_buttonMap[button] = action;
            m_cfgButtons.insert(button);
        }
        ++applied;
    }
    qInfo("[input] input.cfg: applied %d binding(s)", applied);
}

// Keyboard/remote-button remap, config.json's app.remote_keymap.<action>,
// each action's extra keys (key ids, as keyId() gives them). Set from Settings → Controls → Keyboards & Remotes (views/MenuButtons.qml).
// Unlike input.cfg's gamepad rebinds, this is additive: it never removes an
// action's default key, it only adds one more physical key that also fires
// it, so a bad remap can't lock the menus out from a plain keyboard.
void InputManager::loadKeyRemap() {
    m_keyRemap.clear();
    if (!m_appCore)
        return;
    // An action's extra keys: a number for one (0 for none), as every
    // version has written it, or a list of them.
    for (const QString &name : controllers::actionNames()) {
        const Action action = controllers::actionFromName(name);
        const QVariant stored = m_appCore->get_setting(QString(), QStringLiteral("remote_keymap.") + name);
        const QVariantList keys = stored.typeId() == QMetaType::QVariantList ? stored.toList() : QVariantList{ stored };
        for (const QVariant &key : keys) {
            bool ok = false;
            const int qtKey = key.toInt(&ok);
            if (ok && qtKey != 0)
                m_keyRemap[qtKey] = action;
        }
    }
}

// The shared extra keys as they are now, to config.json: each action's that
// differs from what is there. All of them are worked out first, then saved
// in one write of the whole set ("remote_keymap", as a pasted OSD/OS Setup's
// is told): one write synced to the card rather than one for each action,
// none of them saved where the file can't be written (a key moved from one
// action to another is never left with neither), and the save read back
// once (onAppSettingChanged()).
bool InputManager::saveKeyRemap() {
    if (!m_appCore)
        return true;
    QList<QPair<QString, QVariant>> changed;
    for (const QString &name : controllers::actionNames()) {
        const QList<int> ids = extraKeysFor(allKeys(), controllers::actionFromName(name));
        QVariantList list;
        for (const int id : ids)
            list << id;
        const QVariant wanted = list.isEmpty() ? QVariant(0) : list.size() == 1 ? list.first() : QVariant(list);
        const QVariant stored = m_appCore->get_setting(QString(), QStringLiteral("remote_keymap.") + name);
        const bool none = !stored.isValid() || stored.isNull() || (stored.typeId() != QMetaType::QVariantList && stored.toInt() == 0);
        if (list.isEmpty() ? !none : stored != wanted)
            changed << qMakePair(name, wanted);
    }
    if (changed.isEmpty())
        return true;
    // The actions not changed are written back as they are stored.
    QVariantMap keymap = m_appCore->get_setting(QString(), QStringLiteral("remote_keymap")).toMap();
    for (const auto &change : std::as_const(changed))
        keymap.insert(change.first, change.second);
    const bool saved = m_appCore->save_setting(QString(), QStringLiteral("remote_keymap"), keymap);
    if (!saved)
        loadKeyRemap();
    return saved;
}

bool InputManager::setExtraKey(const QString &key, int id, Action a) {
    if (key == allKeys()) {
        if (a == Action::None)
            m_keyRemap.remove(id);
        else
            m_keyRemap[id] = a;
        return saveKeyRemap();
    }
    controllers::Profile &profile = editProfile(key);
    if (a == Action::None)
        profile.bindings.remove(QString::number(id));
    else
        profile.bindings.insert(QString::number(id), controllers::actionName(a));
    return saveProfiles();
}

void InputManager::onAppSettingChanged(const QString &key, const QString &value) {
    Q_UNUSED(value)
    // An action's extra keys saved from their page, or all of them set whole
    // (a pasted OSD/OS Setup's, which AppCore tells by the setting's name).
    if (key == QLatin1String("remote_keymap") || key.startsWith(QStringLiteral("remote_keymap."))) {
        loadKeyRemap();
        // Every keyboard's page, and each keyboard's own, show them.
        emit controllersChanged();
    }
    if (key == QLatin1String("controllers") || key.startsWith(QStringLiteral("controllers."))) {
        loadProfiles();
        rebuildPads();
        publishArcade();
        updateHints();
        emit controllersChanged();
    }
    if (key == QLatin1String("players") || key.startsWith(QStringLiteral("players."))) {
        loadPlayers();
        updatePlayers();
    }
    if (key == QLatin1String("cabinet_lock") || key == QLatin1String("unlock_buttons"))
        loadUnlock();
}

// config.json's app.cabinet_lock ("On") and app.unlock_buttons ([{ input,
// name }], as captureUnlockButtons() keeps them).
void InputManager::loadUnlock() {
    const QStringList names = m_unlockNames;
    m_lockOn = false;
    m_unlockInputs.clear();
    m_unlockNames.clear();
    if (m_appCore) {
        m_lockOn = m_appCore->get_setting(QString(), QStringLiteral("cabinet_lock")).toString() == QLatin1String("On");
        const QVariantList kept = m_appCore->get_setting(QString(), QStringLiteral("unlock_buttons")).toList();
        for (const QVariant &v : kept) {
            const QVariantMap one = v.toMap();
            const QString input = one.value(QStringLiteral("input")).toString();
            if (input.isEmpty() || m_unlockInputs.contains(input) || m_unlockInputs.size() == kUnlockMax)
                continue;
            m_unlockInputs << input;
            m_unlockNames << one.value(QStringLiteral("name")).toString();
        }
    }
    // Held from before, they count once pressed again.
    flushHeldBack();
    m_unlockHeld.clear();
    m_unlockTimer.stop();
    if (m_unlockNames != names)
        emit unlockButtonsChanged();
}

QString InputManager::padInputId(SDL_JoystickID which, const QString &token) const {
    const int player = m_playerPads.indexOf(which);
    return (player >= 0 ? QStringLiteral("p%1").arg(player + 1) : m_pads.value(which).key)
           + QLatin1Char('/') + token;
}

QString InputManager::padInputName(SDL_JoystickID which, const QString &token) const {
    const Pad pad = m_pads.value(which);
    const int player = m_playerPads.indexOf(which);
    return (player >= 0 ? QStringLiteral("P%1").arg(player + 1) : pad.name) + QLatin1Char(' ')
           + padInputLabel(pad, token);
}

void InputManager::captureUnlockButtons(bool on) {
    if (!on) {
        endUnlockCapture(false);
        return;
    }
    // What waited for the rest of the unlock buttons acts first.
    flushHeldBack();
    m_unlockHeld.clear();
    m_unlockTimer.stop();
    m_unlockCapture = true;
    m_captureHeld.clear();
    m_captureHoldTimer.stop();
    m_captureIdleTimer.start();
}

void InputManager::endUnlockCapture(bool saved, bool unsaved) {
    if (!m_unlockCapture)
        return;
    m_unlockCapture = false;
    m_captureHeld.clear();
    m_captureHoldTimer.stop();
    m_captureIdleTimer.stop();
    emit unlockCaptureEnded(saved, unsaved);
}

// What is held while new unlock buttons are waited for: said, and kept once
// it has stayed the same for two seconds, but more than four.
void InputManager::unlockCaptureChanged() {
    QStringList names;
    for (const auto &held : std::as_const(m_captureHeld))
        names << held.second;
    const bool tooMany = m_captureHeld.size() > kUnlockMax;
    emit unlockButtonsHeld(names.join(QStringLiteral(" + ")), tooMany);
    if (m_captureHeld.isEmpty()) {
        m_captureHoldTimer.stop();
        m_captureIdleTimer.start();
        return;
    }
    m_captureIdleTimer.stop();
    if (tooMany)
        m_captureHoldTimer.stop();
    else
        m_captureHoldTimer.start();
}

bool InputManager::unlockPress(const QString &id, const QString &name, const HeldInput &input, bool direction,
                               const std::function<void()> &act) {
    if (m_unlockCapture) {
        const bool known = std::any_of(m_captureHeld.cbegin(), m_captureHeld.cend(),
                                       [&id](const QPair<QString, QString> &held) { return held.first == id; });
        if (!known)
            m_captureHeld.append({ id, name });
        unlockCaptureChanged();
        return true;
    }
    if (!watchingUnlock())
        return false;
    if (!m_unlockInputs.contains(id)) {
        // Another input: what was held back goes first.
        flushHeldBack();
        return false;
    }
    m_unlockHeld.insert(id, input);
    if (m_unlockInputs.size() == 1) {
        // The only unlock button: held, it is the unlock itself, so every
        // press of it would be all of them held, and none would ever act.
        // Its press waits until it is let go, when it acts as a tap
        // (unlockRelease()), or until it has been held long enough, when it
        // never does (unlockHeldOut()). A direction acts at once, as among
        // several, and is let go of as it unlocks.
        m_unlockSince.start();
        m_unlockTimer.start();
        if (direction && m_heldBack.isEmpty())
            return false;
        m_heldBack.append({ id, input.first, act });
        return true;
    }
    if (m_unlockHeld.size() == m_unlockInputs.size()) {
        unlockAllHeld();
        return true;
    }
    if (direction && m_heldBack.isEmpty())
        return false;
    m_heldBack.append({ id, input.first, act });
    if (!m_heldBackTimer.isActive())
        m_heldBackTimer.start();
    return true;
}

bool InputManager::unlockRelease(const QString &id) {
    if (m_unlockCapture) {
        // One held from before the wait goes as it would have.
        const auto held = std::find_if(m_captureHeld.begin(), m_captureHeld.end(),
                                       [&id](const QPair<QString, QString> &h) { return h.first == id; });
        if (held == m_captureHeld.end())
            return false;
        m_captureHeld.erase(held);
        unlockCaptureChanged();
        return true;
    }
    if (m_unlockHeld.contains(id)) {
        // Held long enough while the app was too busy to run the timer out
        // (a slow start): it counts as if it had.
        if (m_unlockTimer.isActive() && m_unlockSince.elapsed() >= kUnlockHoldMs)
            unlockHeldOut();
        m_unlockHeld.remove(id);
        m_unlockTimer.stop();
    }
    // Its press first, had it waited.
    if (heldBack(id))
        flushHeldBack();
    return false;
}

bool InputManager::heldBack(const QString &id) const {
    return std::any_of(m_heldBack.cbegin(), m_heldBack.cend(), [&id](const HeldBack &h) { return h.id == id; });
}

void InputManager::flushHeldBack() {
    m_heldBackTimer.stop();
    const QList<HeldBack> held = std::exchange(m_heldBack, {});
    for (const HeldBack &h : held)
        h.act();
}

// All the unlock buttons held: none of them acts.
void InputManager::unlockAllHeld() {
    quietUnlockHeld();
    m_unlockSince.start();
    m_unlockTimer.start();
}

// The unlock buttons held act no further: a press that waited is dropped,
// what one began before (a direction's move) is let go of, and a key's
// repeats and its release go nowhere.
void InputManager::quietUnlockHeld() {
    m_heldBack.clear();
    m_heldBackTimer.stop();
    for (auto it = m_unlockHeld.cbegin(); it != m_unlockHeld.cend(); ++it) {
        const HeldInput &input = it.value();
        if (input.first == keySource()) {
            m_capturedKeys.insert(input.second);
            continue;
        }
        const Action a = m_heldInputs.take(input);
        if (a != Action::None)
            releaseAction(a);
        else
            releaseCoin(input);
    }
}

// All of them held for kUnlockHoldMs. An only one's press waited for this or
// for its release (unlockPress()): it is dropped here, as several's are once
// they are all held.
void InputManager::unlockHeldOut() {
    m_unlockTimer.stop();
    quietUnlockHeld();
    qInfo("[input] unlock buttons held: %s", qPrintable(unlockButtons()));
    emit unlockRequested();
}

// config.json's app.players: { "1": { key, name, guid }, "2": … }, the
// controller each player has, "" for Auto, and its name and SDL's GUID as it
// was last seen, for while it is away.
void InputManager::loadPlayers() {
    m_playerKeys = QStringList(controllers::kPlayers, QString());
    m_playerNames = m_playerKeys;
    m_playerGuids = m_playerKeys;
    if (!m_appCore)
        return;
    const QVariantMap all = m_appCore->get_setting(QString(), QStringLiteral("players")).toMap();
    for (int p = 0; p < controllers::kPlayers; ++p) {
        const QVariantMap one = all.value(QString::number(p + 1)).toMap();
        // A pad's as an earlier version keyed it, read as it is keyed now.
        m_playerKeys[p] = controllers::currentKey(one.value(QStringLiteral("key")).toString());
        m_playerNames[p] = one.value(QStringLiteral("name")).toString();
        m_playerGuids[p] = one.value(QStringLiteral("guid")).toString();
    }
}

// Saved, and taken up again through appSettingChanged; one that couldn't be
// (a full card) is read back as it was, so what the pads do is what the
// settings say: false then.
bool InputManager::savePlayers() {
    QVariantMap all;
    for (int p = 0; p < controllers::kPlayers; ++p)
        all.insert(QString::number(p + 1), QVariantMap{ { QStringLiteral("key"), m_playerKeys.value(p) },
                                                        { QStringLiteral("name"), m_playerNames.value(p) },
                                                        { QStringLiteral("guid"), m_playerGuids.value(p) } });
    if (m_appCore) {
        if (m_appCore->save_setting(QString(), QStringLiteral("players"), all))
            return true;
        loadPlayers();
        return false;
    }
    updatePlayers();
    return true;
}

// Only each player's GUID, the rest of its entry as it is written: a pad's
// coming isn't a choice, and leaves the players as they were saved (a key as
// an earlier version wrote it stays so).
void InputManager::savePlayerGuids() {
    if (!m_appCore)
        return;
    const QVariantMap all = m_appCore->get_setting(QString(), QStringLiteral("players")).toMap();
    QVariantMap values;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        const QString n = QString::number(p + 1);
        QVariantMap one = all.value(n).toMap();
        if (m_playerKeys.value(p).isEmpty() || one.value(QStringLiteral("key")).toString().isEmpty()
            || one.value(QStringLiteral("guid")).toString() == m_playerGuids.value(p))
            continue;
        one.insert(QStringLiteral("guid"), m_playerGuids.value(p));
        values.insert(QStringLiteral("players.") + n, one);
    }
    m_appCore->save_settings(QString(), values);
}

bool InputManager::setPlayer(int player, const QString &key) {
    return choosePlayer(player, key) && savePlayers();
}

// A player's pad chosen, among the players as they are to be saved
// (savePlayers()): false for a number that is no player's, or a pad that
// isn't there.
bool InputManager::choosePlayer(int player, const QString &key) {
    if (player < 1 || player > controllers::kPlayers)
        return false;
    QString name;
    QString guid;
    int connected = 0;
    for (auto it = m_pads.cbegin(); it != m_pads.cend(); ++it) {
        if (it->key != key || m_suppressedDevices.contains(it.key()))
            continue;
        ++connected;
        if (name.isEmpty()) {
            name = it->name;
            guid = it->guid;
        }
    }
    if (!key.isEmpty() && connected == 0)
        return false;   // only a pad that is there can be chosen
    const int p = player - 1;
    m_playerKeys[p] = key;
    m_playerNames[p] = name;
    m_playerGuids[p] = guid;
    // One pad, one player: a model is as many players as there are of it
    // connected. The others it was go back to Auto, the higher-numbered first.
    int players = 1;
    for (int other = 0; other < controllers::kPlayers && !key.isEmpty(); ++other) {
        if (other == p || m_playerKeys[other] != key || ++players <= connected)
            continue;
        m_playerKeys[other].clear();
        m_playerNames[other].clear();
        m_playerGuids[other].clear();
    }
    return true;
}

QVariantMap InputManager::setPadPlayer(const QString &key, int player) {
    if (!controllers::isPadKey(key) || player < 0 || player > controllers::kPlayers)
        return {};
    const auto result = [](const QString &outcome, const QString &other = QString(), int otherPlayer = 0) {
        return QVariantMap{ { QStringLiteral("outcome"), outcome }, { QStringLiteral("other"), other },
                            { QStringLiteral("otherPlayer"), otherPlayer } };
    };
    if (player == 0) {
        bool chosen = false;
        for (int p = 0; p < controllers::kPlayers; ++p) {
            if (m_playerKeys[p] != key)
                continue;
            m_playerKeys[p].clear();
            m_playerNames[p].clear();
            m_playerGuids[p].clear();
            chosen = true;
        }
        if (!chosen)
            return result(QStringLiteral("already"));
        return result(savePlayers() ? QStringLiteral("set") : QStringLiteral("unsaved"));
    }
    if (padIdOf(key) < 0)
        return result(QStringLiteral("away"));
    const int p = player - 1;
    if (m_playerKeys[p] == key)
        return result(QStringLiteral("already"));
    // The pad that has the number now, chosen for it or by Auto, and the
    // number this one was chosen for.
    const SDL_JoystickID had = m_playerPads.value(p, -1);
    const QString hadKey = m_pads.value(had).key;
    const QString hadName = m_pads.value(had).name;
    const QString chosenKey = m_playerKeys[p];
    const QString chosenName = m_playerNames[p];
    const QString chosenGuid = m_playerGuids[p];
    const int mine = int(m_playerKeys.indexOf(key));
    choosePlayer(player, key);
    // One chosen for it takes this pad's number in its place: the two swap.
    if (!chosenKey.isEmpty() && chosenKey != key && mine >= 0 && m_playerKeys[mine].isEmpty()) {
        m_playerKeys[mine] = chosenKey;
        m_playerNames[mine] = chosenName;
        m_playerGuids[mine] = chosenGuid;
    }
    // Saved together: both pads have their numbers, or neither has moved.
    if (!savePlayers())
        return result(QStringLiteral("unsaved"));
    if (had < 0 || hadKey == key)
        return result(QStringLiteral("set"));
    return result(QStringLiteral("set"), hadName, int(m_playerPads.indexOf(had)) + 1);
}

bool InputManager::resetPlayers() {
    for (int p = 0; p < controllers::kPlayers; ++p) {
        m_playerKeys[p].clear();
        m_playerNames[p].clear();
        m_playerGuids[p].clear();
    }
    return savePlayers();
}

// Who plays: each player's chosen pad if it is there, then the other players,
// Auto's and those whose pad is away until it is back, from the pads left:
// the JAMMA board's stick of the player's number, else the first left, the
// JAMMA board's sticks first, then the others in the order they came. (With
// player 1's pad switched off, the pad in hand plays as player 1.) SDL is
// told each pad's player index, which pads with player lights show (those
// that play none go on from 7); programs OSD/OS starts get the players in
// their environment (controllers::applyPlayersTo()).
void InputManager::updatePlayers() {
    const auto rank = [this](SDL_JoystickID id) {
        const Pad pad = m_pads.value(id);
        if (pad.arcade) {
            const int player = jammaPlayer(pad);
            return player > 0 ? player - 1 : 2;
        }
        return 3;
    };
    QList<SDL_JoystickID> order;
    for (auto it = m_pads.cbegin(); it != m_pads.cend(); ++it) {
        if (!m_suppressedDevices.contains(it.key()))
            order << it.key();
    }
    std::sort(order.begin(), order.end(), [&rank](SDL_JoystickID a, SDL_JoystickID b) {
        const int ra = rank(a), rb = rank(b);
        return ra != rb ? ra < rb : a < b;
    });
    // Pads of one key (two of one model) by their nodes' numbers, in the
    // places they have between them, rather than by when each came: the same
    // order at every start, whichever was plugged in again since. A game's
    // SDL, which can't tell them apart by their GUIDs, is handed the players'
    // nodes in the players' order (controllers::playerJoystickDevices()), so
    // that each plays as the player its light says.
    QHash<QString, QList<int>> placesOf;
    for (int i = 0; i < order.size(); ++i)
        placesOf[m_pads.value(order.at(i)).key] << i;
    for (const QList<int> &places : std::as_const(placesOf)) {
        if (places.size() < 2)
            continue;
        QList<SDL_JoystickID> ids;
        for (const int i : places)
            ids << order.at(i);
        // Only where SDL says each one's node: without, they stay as they came.
        if (std::any_of(ids.cbegin(), ids.cend(), [this](SDL_JoystickID id) { return m_pads.value(id).path.isEmpty(); }))
            continue;
        std::stable_sort(ids.begin(), ids.end(), [this](SDL_JoystickID a, SDL_JoystickID b) {
            return controllers::nodeBefore(m_pads.value(a).path, m_pads.value(b).path);
        });
        for (int j = 0; j < places.size(); ++j)
            order[places.at(j)] = ids.at(j);
    }

    QList<SDL_JoystickID> playing(controllers::kPlayers, -1);
    QSet<SDL_JoystickID> taken;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        if (m_playerKeys.value(p).isEmpty())
            continue;
        for (const SDL_JoystickID id : std::as_const(order)) {
            if (!taken.contains(id) && m_pads.value(id).key == m_playerKeys.value(p)) {
                playing[p] = id;
                taken.insert(id);
                break;
            }
        }
    }
    // A chosen pad not there by its key may be there by another: the same
    // model over another connection, which some pads give another product
    // number (controllers::sameModel()). Not a pad another player chose.
    for (int p = 0; p < controllers::kPlayers; ++p) {
        if (m_playerKeys.value(p).isEmpty() || playing.at(p) >= 0)
            continue;
        for (const SDL_JoystickID id : std::as_const(order)) {
            const Pad pad = m_pads.value(id);
            if (taken.contains(id) || m_playerKeys.contains(pad.key)
                || !controllers::sameModel(m_playerKeys.value(p), m_playerNames.value(p), pad.key, pad.name))
                continue;
            playing[p] = id;
            taken.insert(id);
            qInfo("[input] player %d's pad is here under another key, as the same model: %s (%s)", p + 1,
                  qPrintable(pad.name), qPrintable(pad.key));
            break;
        }
    }
    // The GUID each chosen pad was last seen with, kept with the players for
    // while it is away (publishArcade()).
    bool guidsMoved = false;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        const QString guid = m_pads.value(playing.at(p)).guid;
        if (playing.at(p) < 0 || m_playerKeys.value(p).isEmpty() || guid.isEmpty() || guid == m_playerGuids.value(p))
            continue;
        m_playerGuids[p] = guid;
        guidsMoved = true;
    }
    if (guidsMoved && m_appCore)
        QTimer::singleShot(0, this, [this] { savePlayerGuids(); });
    for (int p = 0; p < controllers::kPlayers; ++p) {
        if (playing.at(p) >= 0)
            continue;
        const auto free = std::find_if(order.cbegin(), order.cend(), [&](SDL_JoystickID id) {
            return !taken.contains(id) && jammaPlayer(m_pads.value(id)) == p + 1;
        });
        const auto first = std::find_if(order.cbegin(), order.cend(), [&](SDL_JoystickID id) {
            return !taken.contains(id);
        });
        const auto chosen = free != order.cend() ? free : first;
        if (chosen != order.cend()) {
            playing[p] = *chosen;
            taken.insert(*chosen);
        }
    }

    int next = controllers::kPlayers;
    for (const SDL_JoystickID id : std::as_const(order)) {
        SDL_GameController *gc = m_controllers.value(id, nullptr);
        if (!gc)
            continue;
        const int p = playing.indexOf(id);
        SDL_GameControllerSetPlayerIndex(gc, p >= 0 ? p : next++);
    }

    QList<QPair<QString, QString>> variables;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        SDL_GameController *gc = m_controllers.value(playing[p], nullptr);
        if (!gc)
            continue;
        SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
        const QString prefix = QStringLiteral("OSDOS_PLAYER%1_").arg(p + 1);
        variables << qMakePair(prefix + QLatin1String("NAME"), m_pads.value(playing[p]).name)
                  << qMakePair(prefix + QLatin1String("GUID"), padGuid(joystick));
#if SDL_VERSION_ATLEAST(2, 24, 0)
        const char *path = SDL_JoystickPath(joystick);
        if (path && *path)
            variables << qMakePair(prefix + QLatin1String("DEVICE"), QString::fromUtf8(path));
#endif
    }
    controllers::setPlayerEnvironment(variables);
    // The pads left out (the real pads Steam's virtual ones stand in for),
    // left out of a game's SDL too: else the first free player gets one, and
    // plays each of a player's presses half a second late.
    QStringList ignored;
    for (const SDL_JoystickID id : std::as_const(m_suppressedDevices)) {
        SDL_GameController *gc = m_controllers.value(id, nullptr);
        if (!gc)
            continue;
        SDL_Joystick *joystick = SDL_GameControllerGetJoystick(gc);
        const QString pad = QString::asprintf("0x%04x/0x%04x", SDL_JoystickGetVendor(joystick),
                                              SDL_JoystickGetProduct(joystick));
        if (!ignored.contains(pad))
            ignored << pad;
    }
    ignored.sort();
    controllers::setIgnoredPads(ignored);
    // Every pad's mapping as this SDL has it, for the emulators' SDL.
    QStringList mappings;
    for (SDL_GameController *gc : std::as_const(m_controllers)) {
        if (char *mapping = SDL_GameControllerMapping(gc)) {
            mappings << controllers::mappingWithoutCrc(QString::fromUtf8(mapping));
            SDL_free(mapping);
        }
    }
    mappings.sort();
    controllers::setPadMappings(mappings);

    // An unlock button is named by its pad's player (padInputId()): one held
    // as the players change counts once pressed again, and a press of it
    // that waited acts now (an only one's waits on no timer).
    if (m_playerPads != playing) {
        flushHeldBack();
        m_unlockHeld.clear();
        m_unlockTimer.stop();
    }
    m_playerPads = playing;
    publishArcade();
    emit playersChanged();
}

QVariantList InputManager::players() const {
    QVariantList list;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        const SDL_JoystickID id = m_playerPads.value(p, -1);
        const auto pad = m_pads.constFind(id);
        const bool on = id >= 0 && pad != m_pads.constEnd();
        list << QVariantMap{ { QStringLiteral("player"), p + 1 },
                             { QStringLiteral("key"), m_playerKeys.value(p) },
                             { QStringLiteral("name"), on ? pad->name : m_playerNames.value(p) },
                             { QStringLiteral("playing"), on ? pad->key : QString() },
                             { QStringLiteral("connected"), on } };
    }
    return list;
}

// config.json's app.controllers: each controller's profile, by its key.
//
// A pad's profile saved by an earlier version, under its whole SDL GUID, is
// read under its key now (controllers::currentKey()), and written under it at
// the next save. Two of them that are one now (the same model under two of
// XInput's slots, or over USB and Bluetooth) give it one: the one with a
// Game Buttons layout chosen, else the first by key; the other stays under
// its old key, listed while it is away, so that nothing set is lost.
void InputManager::loadProfiles() {
    m_profiles.clear();
    m_profileFrom.clear();
    if (!m_appCore)
        return;
    const QVariantMap all = m_appCore->get_setting(QString(), QStringLiteral("controllers")).toMap();
    struct Read { QString key; QString current; controllers::Profile profile; };
    QList<Read> read;
    for (auto it = all.cbegin(); it != all.cend(); ++it) {
        const controllers::Profile profile = controllers::Profile::fromVariant(it.value());
        if (!profile.isEmpty())
            read.append({ it.key(), controllers::currentKey(it.key()), profile });
    }
    // Those under their key now first, then those with a layout chosen, each
    // by key (as QVariantMap has them).
    std::stable_sort(read.begin(), read.end(), [](const Read &a, const Read &b) {
        const bool aCurrent = a.key == a.current, bCurrent = b.key == b.current;
        if (aCurrent != bCurrent)
            return aCurrent;
        return !a.profile.arcadeLayout.isEmpty() && b.profile.arcadeLayout.isEmpty();
    });
    for (const Read &r : std::as_const(read)) {
        const QString key = m_profiles.contains(r.current) ? r.key : r.current;
        if (m_profiles.contains(key))
            continue;
        m_profiles.insert(key, r.profile);
        if (key != r.key)
            m_profileFrom.insert(key, r.key);
        if (!r.profile.name.isEmpty() && !m_seenAs.contains(key))
            m_seenAs.insert(key, { r.profile.name, r.profile.kind, r.profile.sdlType });
    }
}

// Saved whole, so that a profile with nothing left in it goes from
// config.json too, and taken up again through appSettingChanged. One that
// couldn't be saved (a full card) is read back as it was: a binding the page
// reported set would otherwise act until the next start and be gone then.
// False for that.
bool InputManager::saveProfiles() {
    QVariantMap all;
    for (auto it = m_profiles.begin(); it != m_profiles.end();) {
        if (it->isEmpty()) {
            it = m_profiles.erase(it);
            continue;
        }
        all.insert(it.key(), it->toVariant());
        ++it;
    }
    if (m_appCore) {
        if (m_appCore->save_setting(QString(), QStringLiteral("controllers"), all))
            return true;
        loadProfiles();
        return false;
    }
    rebuildPads();
    publishArcade();
    updateHints();
    emit controllersChanged();
    return true;
}

InputManager::Action InputManager::profileAction(const QString &key, const QString &input) const {
    const auto it = m_profiles.constFind(key);
    if (it == m_profiles.constEnd())
        return Action::None;
    return controllers::actionFromName(it->bindings.value(input));
}

void InputManager::noteController(const QString &key) {
    if (key.isEmpty() || key == m_activeController)
        return;
    m_activeController = key;
    emit activeControllerChanged();
}

QVariantList InputManager::controllers() const {
    struct Entry { QString key, name, kind; int count; int order; int jamma; QVariantList players; };   // order 3: not connected
    QList<Entry> entries;
    const auto add = [&entries](const QString &key, const QString &name, const QString &kind, int order,
                                int jamma = 0) {
        for (Entry &e : entries) {
            if (e.key != key)
                continue;
            // The same model plugged in twice, or one device's nodes: one
            // line, its shortest name (a remote's Consumer Control node has
            // the name of its keyboard node and more).
            if (order == 0)
                ++e.count;
            if (name.size() < e.name.size())
                e.name = name;
            if (order < e.order) {
                e.order = order;
                e.kind = kind;
            }
            return;
        }
        entries.append({ key, name, kind, 1, order, jamma, {} });
    };
    for (auto it = m_pads.cbegin(); it != m_pads.cend(); ++it) {
        if (!m_suppressedDevices.contains(it.key()))
            add(it->key, it->name, it->arcade ? QStringLiteral("arcade") : QStringLiteral("gamepad"), 0,
                jammaPlayer(*it));
    }
#ifdef Q_OS_LINUX
    for (const Node *node : m_nodes) {
        if (node->kind == controllers::NodeKind::None)
            continue;   // a mouse, read for its buttons alone (nodeClick())
        const bool keyboard = node->kind == controllers::NodeKind::Keyboard;
        add(node->key, node->name, keyboard ? QStringLiteral("keyboard") : QStringLiteral("remote"), keyboard ? 1 : 2);
    }
#endif
    // Away, with settings of their own: to look at, or to take back to the
    // defaults.
    const int connected = entries.size();
    for (auto it = m_profiles.cbegin(); it != m_profiles.cend(); ++it) {
        if (std::any_of(entries.cbegin(), entries.cbegin() + connected, [&it](const Entry &e) { return e.key == it.key(); }))
            continue;
        const bool pad = controllers::isPadKey(it.key());
        QString kind = it->kind;
        if (kind.isEmpty())
            kind = pad ? QStringLiteral("gamepad") : QStringLiteral("keyboard");
        entries.append({ it.key(), it->name.isEmpty() ? it.key() : it->name, kind, 0, 3, 0, {} });
    }
    // The numbers each pad plays as.
    for (int p = 0; p < controllers::kPlayers; ++p) {
        const auto pad = m_pads.constFind(m_playerPads.value(p, -1));
        if (pad == m_pads.constEnd())
            continue;
        for (Entry &e : entries) {
            if (e.key == pad->key && e.order < 3)
                e.players << p + 1;
        }
    }
    std::stable_sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
        return a.order != b.order ? a.order < b.order : a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    QVariantList list;
    for (const Entry &e : entries)
        list << QVariantMap{ { QStringLiteral("key"), e.key }, { QStringLiteral("name"), e.name },
                             { QStringLiteral("kind"), e.kind }, { QStringLiteral("count"), e.count },
                             { QStringLiteral("present"), e.order < 3 }, { QStringLiteral("jamma"), e.jamma },
                             { QStringLiteral("players"), e.players } };
    return list;
}

QVariantMap InputManager::controllerPage(const QString &key) const {
    const controllers::Profile profile = m_profiles.value(key);
    // Its settings' name, or what it was seen as, for one away.
    const Seen seen = m_seenAs.value(key);
    QString name = profile.name.isEmpty() ? seen.name : profile.name;
    QString kind = profile.name.isEmpty() ? seen.kind : profile.kind;
    bool present = false;
    int count = 0;
    QVariantList players;
    const bool all = key == allKeys();
    if (all) {
        name = QStringLiteral("All Keyboards & Remotes");
        kind = QStringLiteral("keys");
        present = true;
    }
    const QVariantList listed = all ? QVariantList() : controllers();
    for (const QVariant &v : listed) {
        const QVariantMap c = v.toMap();
        if (c.value(QStringLiteral("key")).toString() == key) {
            name = c.value(QStringLiteral("name")).toString();
            kind = c.value(QStringLiteral("kind")).toString();
            present = c.value(QStringLiteral("present")).toBool();
            count = c.value(QStringLiteral("count")).toInt();
            players = c.value(QStringLiteral("players")).toList();
            break;
        }
    }

    const bool isPad = controllers::isPadKey(key);
    const Pad pad = isPad ? padOf(key, name) : Pad();
    // A pad connected lists the inputs it has; one away, all its map names.
    SDL_GameController *gc = isPad ? padController(key) : nullptr;

    QVariantList rows;
    for (const QString &action : controllers::actionNames()) {
        const Action a = controllers::actionFromName(action);
        QStringList names;
        QVariantList inputs;
        QString value;
        if (isPad) {
            const QStringList tokens = padTokensFor(pad, gc, a);
            for (const QString &token : tokens) {
                const QString label = padInputLabel(pad, token);
                names << label;
                inputs << QVariantMap{ { QStringLiteral("input"), token }, { QStringLiteral("label"), label } };
            }
            value = names.isEmpty() ? QStringLiteral("None") : names.join(QStringLiteral(", "));
        } else {
            // The action's own key, every keyboard's extra keys, then its own.
            names << controllers::actionKeyName(a);
            if (!all) {
                const QList<int> shared = extraKeysFor(allKeys(), a);
                for (const int id : shared) {
                    if (profileAction(key, QString::number(id)) == Action::None)
                        names << keyDisplayName(id) + QStringLiteral(" (all)");
                }
            }
            const QList<int> own = extraKeysFor(key, a);
            for (const int id : own) {
                const QString label = keyDisplayName(id);
                names << label;
                inputs << QVariantMap{ { QStringLiteral("input"), QString::number(id) }, { QStringLiteral("label"), label } };
            }
            value = names.join(QStringLiteral(" + "));
        }
        rows << QVariantMap{ { QStringLiteral("action"), action },
                             { QStringLiteral("label"), controllers::actionLabel(action) },
                             { QStringLiteral("value"), value },
                             { QStringLiteral("first"), names.value(0, QStringLiteral("None")) },
                             { QStringLiteral("inputs"), inputs } };
    }
    return QVariantMap{ { QStringLiteral("key"), key }, { QStringLiteral("name"), name },
                        { QStringLiteral("kind"), kind.isEmpty() ? (isPad ? QStringLiteral("gamepad") : QStringLiteral("keyboard")) : kind },
                        { QStringLiteral("present"), present },
                        { QStringLiteral("count"), count },
                        { QStringLiteral("players"), players },
                        { QStringLiteral("player"), isPad ? int(m_playerKeys.indexOf(key)) + 1 : 0 },
                        { QStringLiteral("labels"), controllers::labelStyleName(profile.labels) },
                        { QStringLiteral("labelsInUse"), isPad ? controllers::labelStyleTitle(pad.labels) : QString() },
                        { QStringLiteral("labelStyles"), isPad ? controllers::labelStyles() : QVariantList() },
                        { QStringLiteral("jamma"), isPad ? jammaPlayer(pad) : 0 },
                        { QStringLiteral("arcade"), isPad ? controllers::arcadeLayoutTitle(arcadeLayoutOf(key)) : QString() },
                        { QStringLiteral("rows"), rows } };
}

void InputManager::captureController(const QString &key, int seconds) {
    captureControllers(key.isEmpty() ? QStringList() : QStringList{ key }, seconds);
}

void InputManager::captureControllers(const QStringList &keys, int seconds) {
    m_captureControllers = keys;
    m_captureControllers.removeAll(QString());
    m_captureEnds = m_captureControllers.isEmpty() ? 0
                  : m_clock.elapsed() + qint64(qMax(seconds, 1)) * 1000 + kCaptureSlackMs;
    // What is held of a controller no longer waited for answers nothing: its
    // release is only a release.
    for (auto it = m_capturePresses.begin(); it != m_capturePresses.end();)
        it = m_captureControllers.contains(it->key) ? std::next(it) : m_capturePresses.erase(it);
    armCaptureStop();
}

void InputManager::capturePressed(const HeldInput &held, const QString &key, const QString &input,
                                  const QString &label) {
    for (const CapturePress &press : std::as_const(m_capturePresses)) {
        if (press.held == held)
            return;   // held already: its release went missing
    }
    m_capturePresses.append({ held, key, input, label, m_clock.elapsed() });
    armCaptureStop();
    emit controllerInputDown(key, input, label);
}

// An input let go: true for one a wait took, a tap if the wait is still on.
bool InputManager::captureReleased(const HeldInput &held) {
    for (int i = 0; i < m_capturePresses.size(); ++i) {
        if (m_capturePresses.at(i).held != held)
            continue;
        const CapturePress press = m_capturePresses.takeAt(i);
        armCaptureStop();
        if (capturing(press.key))
            emit controllerInputCaptured(press.key, press.input, press.label);
        return true;
    }
    return false;
}

void InputManager::armCaptureStop() {
    if (m_capturePresses.isEmpty()) {
        m_captureStopTimer.stop();
        return;
    }
    const qint64 left = m_capturePresses.first().at + kCaptureHoldMs - m_clock.elapsed();
    m_captureStopTimer.start(int(qMax<qint64>(0, left)));
}

// The oldest press held long enough: the wait's way out. What is held
// answers nothing from here on, whichever is let go first.
void InputManager::captureHeldOut() {
    if (m_capturePresses.isEmpty())
        return;
    const QString key = m_capturePresses.first().key;
    m_capturePresses.clear();
    if (capturing(key))
        emit captureHeld(key);
}

void InputManager::watchJammaPins(bool on) {
    m_jammaPins->watch(on);
}

void InputManager::setJammaProgram(const QString &program) {
    m_jammaPins->setProgram(program);
}

bool InputManager::capturing(const QString &key) const {
    return !key.isEmpty() && m_captureControllers.contains(key) && m_clock.elapsed() < m_captureEnds;
}

// Its profile, to change, with what it is as it's seen now.
controllers::Profile &InputManager::editProfile(const QString &key) {
    const QVariantMap page = controllerPage(key);
    controllers::Profile &profile = m_profiles[key];
    profile.name = page.value(QStringLiteral("name")).toString();
    profile.kind = page.value(QStringLiteral("kind")).toString();
    if (const int type = m_seenAs.value(key).sdlType)
        profile.sdlType = type;
    return profile;
}

QVariantMap InputManager::bindControllerInput(const QString &key, const QString &input, const QString &action) {
    bool ok = false;
    const Action wanted = controllers::actionFromName(action, &ok);
    if (key.isEmpty() || input.isEmpty() || !ok)
        return {};
    const QString token = input.toLower();
    const bool isPad = controllers::isPadKey(key);
    if (isPad) {
        // A pad keeps a Select / OK, a Back, an Up and a Down, or the menus
        // would be out of its reach: a button pressed again to start the
        // wait, say.
        const auto live = livePad(key);
        if (live != m_pads.cend()) {
            const Action does = padInputAction(*live, token);
            if (does == wanted)
                return captureOutcome(QStringLiteral("already"), does);
            if (essentialAction(does) && padInputsFor(live.key(), does) <= 1)
                return captureOutcome(QStringLiteral("only"), does);
        }
    } else {
        // A keyboard's or a remote's keys keep their own actions: only extra
        // keys are set, and "none" takes one away.
        const QVariantMap capture = keyCapture(key, token.toInt(), action);
        if (capture.value(QStringLiteral("outcome")).toString() != QLatin1String("set"))
            return capture;
        return captureOutcome(setExtraKey(key, token.toInt(), wanted) ? QStringLiteral("set") : QStringLiteral("unsaved"),
                              wanted);
    }
    controllers::Profile &profile = editProfile(key);
    profile.bindings.insert(token, action);
    if (!saveProfiles())
        return captureOutcome(QStringLiteral("unsaved"), wanted);
    return captureOutcome(QStringLiteral("set"), wanted);
}

QVariantMap InputManager::replaceControllerInput(const QString &key, const QString &input, const QString &action) {
    bool ok = false;
    const Action wanted = controllers::actionFromName(action, &ok);
    if (key.isEmpty() || input.isEmpty() || !ok || wanted == Action::None)
        return {};
    const QString token = input.toLower();
    QStringList cleared;
    if (!controllers::isPadKey(key)) {
        const int id = token.toInt();
        QVariantMap capture = keyCapture(key, id, action);
        const QString outcome = capture.value(QStringLiteral("outcome")).toString();
        // The action's other extra keys go once the new one is in: one that
        // does it already may be the one to keep.
        const QList<int> extras = extraKeysFor(key, wanted);
        const bool keeps = outcome == QLatin1String("already") && extras.contains(id) && extras.size() > 1;
        if (outcome != QLatin1String("set") && !keeps)
            return capture;
        bool saved = keeps || setExtraKey(key, id, wanted);
        for (const int old : extras) {
            if (old == id || !saved)
                continue;
            cleared << keyDisplayName(old);
            saved = setExtraKey(key, old, Action::None);
        }
        capture = captureOutcome(saved ? QStringLiteral("set") : QStringLiteral("unsaved"), wanted);
        capture.insert(QStringLiteral("cleared"), cleared);
        return capture;
    }

    const SDL_JoystickID id = padIdOf(key);
    if (id < 0)
        return {};
    const Pad pad = m_pads.value(id);
    const Action does = padInputAction(pad, token);
    QStringList old = padTokensFor(pad, m_controllers.value(id, nullptr), wanted);
    old.removeAll(token);
    if (does == wanted && old.isEmpty())
        return captureOutcome(QStringLiteral("already"), does);
    // The input pressed was the pad's only Select / OK, Back, Up or Down:
    // the first of those it takes the place of does that instead.
    QString taker;
    if (does != wanted && essentialAction(does) && padInputsFor(id, does) <= 1) {
        if (old.isEmpty())
            return captureOutcome(QStringLiteral("only"), does);
        taker = old.takeFirst();
    }
    controllers::Profile &profile = editProfile(key);
    profile.bindings.insert(token, action);
    for (const QString &gone : std::as_const(old)) {
        profile.bindings.insert(gone, QStringLiteral("none"));
        cleared << padInputLabel(pad, gone);
    }
    if (!taker.isEmpty())
        profile.bindings.insert(taker, controllers::actionName(does));
    if (!saveProfiles())
        return captureOutcome(QStringLiteral("unsaved"), wanted);
    QVariantMap result = captureOutcome(taker.isEmpty() ? QStringLiteral("set") : QStringLiteral("swapped"), wanted);
    result.insert(QStringLiteral("cleared"), cleared);
    if (!taker.isEmpty()) {
        result.insert(QStringLiteral("other"), padInputLabel(pad, taker));
        result.insert(QStringLiteral("otherAction"), controllers::actionLabel(controllers::actionName(does)));
    }
    return result;
}

QVariantMap InputManager::removeControllerInput(const QString &key, const QString &input) {
    if (key.isEmpty() || input.isEmpty())
        return {};
    if (controllers::isPadKey(key))
        return bindControllerInput(key, input, QStringLiteral("none"));
    const int id = input.toInt();
    const bool all = key == allKeys();
    const bool own = all ? m_keyRemap.contains(id) : m_profiles.value(key).bindings.contains(QString::number(id));
    const Action does = all ? m_keyRemap.value(id, Action::None) : profileAction(key, QString::number(id));
    if (!own)
        return captureOutcome(QStringLiteral("other"), does);
    if (!canLoseKey(key, id, does))
        return captureOutcome(QStringLiteral("only"), does);
    return captureOutcome(setExtraKey(key, id, Action::None) ? QStringLiteral("set") : QStringLiteral("unsaved"),
                          Action::None);
}

QVariantMap InputManager::inputRoles(const QString &key, const QString &input) const {
    const QString token = input.toLower();
    QString action, game;
    Action does = Action::None;
    if (controllers::isPadKey(key)) {
        const Pad pad = padOf(key, m_seenAs.value(key).name);
        does = padInputAction(pad, token);
        const QStringList inputs = arcadeInputsOf(key);
        const int at = int(inputs.indexOf(token));
        // Under Default MAME and FinalBurn Neo number another pad's buttons
        // their own ways: only its Coin and Start are OSD/OS's. Under Auto
        // the row is a game of up to four buttons'.
        const bool theirs = arcadeLayoutOf(key) == QLatin1String("default") && !jammaPlayer(pad);
        if (token == QLatin1String("guide"))
            game = QStringLiteral("MAME's menu");
        else if (!controllers::isArcadeToken(token))
            game = QStringLiteral("Joystick");
        else if (at >= 0 && !(theirs && at < controllers::kArcadeCoin))
            game = controllers::arcadeInputLabel(at);
        else if (theirs)
            game = QStringLiteral("Engine's");
    } else {
        does = keyDoes(key == allKeys() ? m_activeController : key, token.toInt());
    }
    if (does != Action::None)
        action = controllers::actionLabel(controllers::actionName(does));
    return QVariantMap{ { QStringLiteral("action"), action }, { QStringLiteral("game"), game } };
}

bool InputManager::setControllerLabels(const QString &key, const QString &style) {
    if (key.isEmpty())
        return false;
    editProfile(key).labels = controllers::labelStyleFromName(style);
    return saveProfiles();
}

bool InputManager::resetController(const QString &key) {
    if (key.isEmpty())
        return false;
    // Every keyboard's and remote's extra keys.
    if (key == allKeys()) {
        m_keyRemap.clear();
        return saveKeyRemap();
    }
    m_profiles.remove(key);
    return saveProfiles();
}

// ── Arcade Buttons ────────────────────────────────────────────────────────────

QStringList InputManager::arcadeInputsOf(const QString &key, bool manyButtons) const {
    const QStringList inputs = arcadeRowOf(key, manyButtons);
    SDL_GameController *gc = padController(key);
    return gc ? controllers::arcadeActing(inputs, padShape(gc)) : inputs;
}

QStringList InputManager::arcadeRowOf(const QString &key, bool manyButtons) const {
    const QString layout = arcadeLayoutOf(key);
    if (layout == QLatin1String("default"))
        return controllers::arcadeDefaultInputs();
    if (layout == QLatin1String("auto"))
        return controllers::arcadeAutoInputs(manyButtons, controllers::isJammaStick(m_seenAs.value(key).name));
    return m_profiles.value(key).arcade;
}

QString InputManager::arcadeLayoutOf(const QString &key) const {
    const QString chosen = m_profiles.value(key).arcadeLayout;
    if (!chosen.isEmpty())
        return chosen;
    const Seen seen = m_seenAs.value(key);
    return knownPadType(seen.sdlType) && !controllers::isJammaStick(seen.name) ? QStringLiteral("auto")
                                                                              : QStringLiteral("default");
}

bool InputManager::knownPadType(int sdlType) {
    return sdlType != SDL_CONTROLLER_TYPE_UNKNOWN && sdlType != SDL_CONTROLLER_TYPE_VIRTUAL;
}

SDL_GameController *InputManager::padController(const QString &key) const {
    const auto live = livePad(key);
    return live != m_pads.cend() ? m_controllers.value(live.key(), nullptr) : nullptr;
}

bool InputManager::saveArcade(const QString &key, const QString &layout, const QStringList &inputs) {
    controllers::Profile &profile = editProfile(key);
    profile.arcadeLayout = layout;
    profile.arcade = inputs;
    // Custom's inputs are kept while another layout is chosen.
    if (layout == QLatin1String("custom"))
        profile.arcadeCustom = inputs;
    return saveProfiles();
}

QVariantMap InputManager::arcadePage(const QString &key) const {
    if (!controllers::isPadKey(key))
        return {};
    const QVariantMap controller = controllerPage(key);
    const QString name = controller.value(QStringLiteral("name")).toString();
    const Pad pad = padOf(key, name);
    const int jamma = jammaPlayer(pad);
    const QString layout = arcadeLayoutOf(key);

    QVariantList layouts;
    for (const QString &l : controllers::arcadeLayouts())
        layouts << QVariantMap{ { QStringLiteral("layout"), l }, { QStringLiteral("title"), controllers::arcadeLayoutTitle(l) } };

    // What a pad connected has; one away may have any of them.
    SDL_GameController *gc = padController(key);
    const controllers::PadShape shape = padShape(gc);

    // Under Default MAME and FinalBurn Neo each number another pad's buttons
    // their own way: only its Back and Start are Coin and Start in both.
    // Under Auto the rows are a game of up to four buttons', and manyRows a
    // game of five or more's.
    const auto rowsOf = [&](const QStringList &inputs) {
        QVariantList rows;
        for (int i = 0; i < controllers::kArcadeInputs; ++i) {
            const bool theirs = layout == QLatin1String("default") && !jamma && i < controllers::kArcadeCoin;
            const QString token = inputs.value(i);
            rows << QVariantMap{ { QStringLiteral("input"), controllers::arcadeInputName(i) },
                                 { QStringLiteral("label"), controllers::arcadeInputLabel(i) },
                                 { QStringLiteral("token"), token },
                                 { QStringLiteral("value"), theirs ? QStringLiteral("Engine's")
                                                            : token.isEmpty() || (gc && !shape.has(token)) ? QStringLiteral("None")
                                                            : padInputLabel(pad, token) } };
        }
        return rows;
    };
    const QVariantList rows = rowsOf(arcadeInputsOf(key));
    const QVariantList manyRows = layout == QLatin1String("auto") ? rowsOf(arcadeInputsOf(key, true)) : QVariantList();

    QVariantList choices;
    for (const QString &token : controllers::arcadeTokens()) {
        if (!gc || shape.has(token))
            choices << QVariantMap{ { QStringLiteral("token"), token }, { QStringLiteral("label"), padInputLabel(pad, token) } };
    }

    return QVariantMap{ { QStringLiteral("key"), key }, { QStringLiteral("name"), name },
                        { QStringLiteral("present"), controller.value(QStringLiteral("present")) },
                        { QStringLiteral("jamma"), jamma },
                        { QStringLiteral("layout"), layout },
                        { QStringLiteral("layoutTitle"), controllers::arcadeLayoutTitle(layout) },
                        { QStringLiteral("layouts"), layouts },
                        { QStringLiteral("rows"), rows },
                        { QStringLiteral("manyRows"), manyRows },
                        { QStringLiteral("choices"), choices } };
}

bool InputManager::setArcadeLayout(const QString &key, const QString &layout) {
    if (!controllers::isPadKey(key) || !controllers::arcadeLayouts().contains(layout))
        return false;
    // Auto and Default kept as chosen: Default chosen on a pad SDL knows by
    // its kind stays over Auto.
    if (layout == QLatin1String("default") || layout == QLatin1String("auto"))
        return saveArcade(key, layout, {});
    if (layout == QLatin1String("custom"))
        return saveArcade(key, layout, m_profiles.value(key).arcadeCustom.isEmpty() ? arcadeInputsOf(key)
                                                                                  : m_profiles.value(key).arcadeCustom);
    return saveArcade(key, layout,
                      controllers::arcadeLayoutInputs(layout, jammaPlayer(padOf(key, m_seenAs.value(key).name)) > 0));
}

QVariantMap InputManager::setArcadeInput(const QString &key, const QString &input, const QString &token) {
    int index = -1;
    for (int i = 0; i < controllers::kArcadeInputs && index < 0; ++i) {
        if (input == controllers::arcadeInputName(i))
            index = i;
    }
    const QString wanted = token.toLower();
    if (!controllers::isPadKey(key) || index < 0 || (wanted.isEmpty() && needsInput(index)))
        return {};
    const QString label = wanted.isEmpty() ? QStringLiteral("None") : padInputLabel(padOf(key, m_seenAs.value(key).name), wanted);
    const auto outcome = [&label](const QString &outcome, const QString &other = QString()) {
        return QVariantMap{ { QStringLiteral("outcome"), outcome }, { QStringLiteral("label"), label },
                            { QStringLiteral("other"), other } };
    };
    // Guide shows MAME's menu.
    if (wanted == QLatin1String("guide"))
        return outcome(QStringLiteral("menu"));
    if (!wanted.isEmpty() && !controllers::isArcadeToken(wanted))
        return outcome(QStringLiteral("joystick"));
    QStringList inputs = arcadeInputsOf(key);
    // Set under Default, it is a layout of its own, the pad's own inputs as
    // it starts from; under Auto, the row shown, a game of up to four
    // buttons'.
    if (arcadeLayoutOf(key) != QLatin1String("default") && inputs.value(index) == wanted)
        return outcome(QStringLiteral("already"));
    // One input, one of them: the one that had it takes this one's, none for
    // one the pad hasn't, unless that would leave Coin or Start none.
    const int other = wanted.isEmpty() ? -1 : inputs.indexOf(wanted);
    SDL_GameController *gc = padController(key);
    const QString own = gc && !padShape(gc).has(inputs.at(index)) ? QString() : inputs.at(index);
    if (other >= 0 && other != index && needsInput(other) && own.isEmpty())
        return outcome(QStringLiteral("kept"), controllers::arcadeInputLabel(other));
    if (other >= 0 && other != index)
        inputs[other] = own;
    inputs[index] = wanted;
    if (!saveArcade(key, QStringLiteral("custom"), inputs))
        return outcome(QStringLiteral("unsaved"));
    return other >= 0 && other != index ? outcome(QStringLiteral("swapped"), controllers::arcadeInputLabel(other))
                                        : outcome(QStringLiteral("set"));
}

QString InputManager::setArcadeInputs(const QString &key, const QStringList &tokens) {
    if (!controllers::isPadKey(key) || tokens.size() != controllers::kArcadeInputs)
        return QString();
    QStringList inputs;
    for (const QString &t : tokens) {
        const QString token = t.toLower();
        if (token.isEmpty() ? needsInput(int(inputs.size()))
                            : !controllers::isArcadeToken(token) || inputs.contains(token))
            return QString();
        inputs << token;
    }
    return saveArcade(key, QStringLiteral("custom"), inputs) ? QStringLiteral("set") : QStringLiteral("unsaved");
}

// Coin and Start: a game can't be played without them.
bool InputManager::needsInput(int index) {
    return index == controllers::kArcadeCoin || index == controllers::kArcadeStart;
}

QString InputManager::arcadeLabel(const QString &key, const QString &input) const {
    if (!controllers::isPadKey(key))
        return QString();
    const Pad pad = padOf(key, m_seenAs.value(key).name);
    for (int i = 0; i < controllers::kArcadeInputs; ++i) {
        if (input != controllers::arcadeInputName(i))
            continue;
        // Under Default another pad's buttons are the emulators' to number.
        if (arcadeLayoutOf(key) == QLatin1String("default") && !jammaPlayer(pad) && i < controllers::kArcadeCoin)
            return QString();
        const QString token = arcadeInputsOf(key).value(i);
        SDL_GameController *gc = padController(key);
        return token.isEmpty() || (gc && !padShape(gc).has(token)) ? QString() : padInputLabel(pad, token);
    }
    return QString();
}

controllers::PadShape InputManager::padShape(SDL_GameController *gc) {
    controllers::PadShape shape;
    if (!gc)
        return shape;
    for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) {
        if (SDL_GameControllerHasButton(gc, SDL_GameControllerButton(b)))
            shape.inputs.insert(buttonToken(b));
    }
    // MAME takes a Switch Pro Controller's triggers, and a pair of Joy-Cons',
    // for buttons, as they are.
    bool digitalTriggers = SDL_GameControllerGetType(gc) == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_PRO;
#if SDL_VERSION_ATLEAST(2, 24, 0)
    digitalTriggers = digitalTriggers || SDL_GameControllerGetType(gc) == SDL_CONTROLLER_TYPE_NINTENDO_SWITCH_JOYCON_PAIR;
#endif
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; ++a) {
        const auto axis = SDL_GameControllerAxis(a);
        if (!SDL_GameControllerHasAxis(gc, axis))
            continue;
        const QString name = QString::fromLatin1(SDL_GameControllerGetStringForAxis(axis));
        shape.inputs.insert(name);
        const bool trigger = axis == SDL_CONTROLLER_AXIS_TRIGGERLEFT || axis == SDL_CONTROLLER_AXIS_TRIGGERRIGHT;
        if (trigger && (digitalTriggers || SDL_GameControllerGetBindForAxis(gc, axis).bindType == SDL_CONTROLLER_BINDTYPE_BUTTON))
            shape.buttonTriggers.insert(name);
    }
    return shape;
}

// Each player's pad's Arcade Buttons, by what that pad has: none for a
// player without a pad, or whose pad has no layout of its own (Engine's);
// on Auto both its rows, a game of up to four buttons' and of five or more's.
void InputManager::publishArcade() {
    QList<controllers::ArcadeBinds> players;
    for (int p = 0; p < controllers::kPlayers; ++p) {
        controllers::ArcadeBinds binds;
        const SDL_JoystickID id = m_playerPads.value(p, -1);
        SDL_GameController *gc = m_controllers.value(id, nullptr);
        // A player whose chosen pad is away, with no other to play as it:
        // its layout from its settings, by the shape it was last seen with
        // (else a standard pad's), and the GUID and name it was last seen
        // with, for the engines that take a pad that comes in the middle of
        // a game.
        const bool away = !gc && !m_playerKeys.value(p).isEmpty() && !m_joysticksReleasedForHandoff;
        const QString key = away ? m_playerKeys.value(p) : m_pads.value(id).key;
        const QString layout = arcadeLayoutOf(key);
        if (gc || away) {
            binds.key = key;
            binds.name = away ? m_playerNames.value(p) : m_pads.value(id).name;
            binds.layout = layout;
            binds.away = away;
            binds.guid = away ? m_playerGuids.value(p) : m_pads.value(id).guid;
        }
        if ((gc || away) && layout != QLatin1String("default")) {
            const controllers::PadShape shape = gc ? padShape(gc) : m_seenShapes.value(key, controllers::fullPadShape());
            const auto bind = [&shape](const QStringList &row, QStringList &mame, QStringList &retroarch,
                                       QStringList &sdl) {
                for (const QString &token : controllers::arcadeActing(row, shape)) {
                    mame << controllers::mameInput(shape, token);
                    retroarch << (shape.has(token) ? controllers::retroarchBind(token) : QString());
                    sdl << (shape.has(token) ? token : QString());
                }
            };
            bind(arcadeRowOf(key), binds.mame, binds.retroarch, binds.sdl);
            if (layout == QLatin1String("auto")) {
                binds.automatic = true;
                bind(arcadeRowOf(key, true), binds.mameMany, binds.retroarchMany, binds.sdlMany);
            }
        } else if (gc && controllers::isJammaStick(binds.name)) {
            // A JAMMA board's stick on Engine's: its buttons 1 to 8 in order
            // for the recomp engines' programs too, as MAME numbers them,
            // where a program's own layout, by a pad's buttons' names, would
            // put them out of order.
            const controllers::PadShape shape = padShape(gc);
            for (const QString &token : controllers::arcadeActing(controllers::arcadeDefaultInputs(), shape))
                binds.sdl << (shape.has(token) ? token : QString());
        }
        players << binds;
    }
    controllers::setPlayerArcade(players);
}


#ifdef Q_OS_LINUX
// The keyboards and remotes, from their /dev/input nodes (read-only, never
// grabbed, so Qt goes on reading them too): each node of one device, by its
// bus, vendor and product, under that device's key.
//
// Most keep sending their keys to Qt, and are read here only to tell whose a
// key is (m_keySources, eventFilter()). Not a "Consumer Control" node: some
// remote/keyboard USB combos expose their Consumer Page HID buttons (Home,
// Back, Menu, the coloured buttons, zoom, media transport...) as a node of
// their own beside the keyboard's. Qt's evdev keyboard handler doesn't read
// such a node; libinput takes it for a keyboard, but its keymap has no
// symbol for some of those buttons (OK, Select). They are acted on from
// here, as kEvdevKeyBase + their KEY_* code, through the device's own
// bindings, the shared remap (m_keyRemap) and a remote's OK
// (defaultKeyAction()); Qt's copy of a press taken here is dropped
// (m_consumerTaken), and one not taken goes on as Qt's key.
//
// Looked at again whenever /dev/input changes (a Bluetooth keyboard makes its
// node as it connects) and, while a node can't be opened yet (udev gives it
// to the input group a moment after it appears), every second for a while.
// /dev/input, or /dev while there is none: the kernel makes the folder with
// the first input device, and takes it away with the last.
void InputManager::watchNodes() {
    const QString input = QStringLiteral("/dev/input");
    const QString dev = QStringLiteral("/dev");
    const QStringList watched = m_nodeWatcher.directories();
    if (QFileInfo::exists(input)) {
        if (!watched.contains(input)) {
            m_nodeWatcher.removePath(dev);
            m_nodeWatcher.addPath(input);
        }
    } else if (!watched.contains(dev)) {
        m_nodeWatcher.removePath(input);
        m_nodeWatcher.addPath(dev);
    }
}

void InputManager::scanNodes() {
    // Gone: unplugged (the device answers ENODEV), or its node removed. A
    // node of the tests' own (adoptNodeForTest) goes as its pipe closes.
    const QList<Node *> open = m_nodes;
    bool changed = false;
    for (Node *node : open) {
        if (!node->path.startsWith(QLatin1String("/dev/")))
            continue;
        struct input_id id;
        if (::ioctl(node->fd, EVIOCGID, &id) < 0 || !QFileInfo::exists(node->path)) {
            closeNode(node);
            changed = true;
        }
    }

    const QDir dir(QStringLiteral("/dev/input"));
    const QStringList entries = dir.entryList(QStringList() << QStringLiteral("event*"), QDir::System);
    bool denied = false;
    for (const QString &entry : entries) {
        const QString path = dir.filePath(entry);
        if (std::any_of(m_nodes.cbegin(), m_nodes.cend(), [&path](const Node *n) { return n->path == path; }))
            continue;
        const int fd = ::open(path.toUtf8().constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            denied = denied || errno == EACCES;
            continue;
        }
        constexpr int kBitsPerLong = 8 * sizeof(unsigned long);
        unsigned long bits[(KEY_MAX + kBitsPerLong) / kBitsPerLong] = {};
        char name[256] = {};
        struct input_id id = {};
        if (::ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0 || ::ioctl(fd, EVIOCGID, &id) < 0
            || ::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) {
            ::close(fd);
            continue;
        }
        // A TV's remote through HDMI-CEC: its node is there whenever the Pi's
        // HDMI is, and silent, as nothing here sets CEC up.
        if (id.bustype == BUS_CEC) {
            ::close(fd);
            continue;
        }
        QSet<int> keys;
        for (int k = 0; k <= KEY_MAX; ++k) {
            if ((bits[k / kBitsPerLong] >> (k % kBitsPerLong)) & 1UL)
                keys.insert(k);
        }
        const QString nodeName = QString::fromUtf8(name).trimmed();
        // A USB sound card's volume HID by name, even when it also reports
        // Play/Pause and would otherwise look like a remote.
        if (controllers::looksLikeUsbAudioHid(nodeName)) {
            ::close(fd);
            continue;
        }
        // A mouse's node too, its buttons its own or beside a remote's keys:
        // they are read from it while the window can't take a click
        // (nodeClick()).
        const controllers::NodeKind kind = controllers::classifyNode(keys);
        const bool mouse = controllers::hasMouseButtons(keys);
        if (kind == controllers::NodeKind::None && !mouse) {
            ::close(fd);
            continue;
        }
        addNode(fd, path, nodeName,
                controllers::evdevKey(id.bustype, id.vendor, id.product), kind, mouse);
        // A mouse alone is no device of the list's.
        changed = changed || kind != controllers::NodeKind::None;
    }

    if (!denied)
        m_nodeRetries = 0;
    else if (m_nodeRetries < 10) {
        ++m_nodeRetries;
        m_nodeScanTimer.start(1000);
    }
    if (changed)
        emit controllersChanged();
}

// A node opened: read as its events come (readNode()), and listed under its
// device.
void InputManager::addNode(int fd, const QString &path, const QString &name, const QString &key,
                           controllers::NodeKind kind, bool mouse) {
    Node *node = new Node;
    node->fd = fd;
    node->path = path;
    node->key = key;
    node->name = name;
    node->kind = kind;
    node->mouse = mouse;
    node->consumer = node->name.contains(QStringLiteral("Consumer Control"), Qt::CaseInsensitive);
    node->notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(node->notifier, &QSocketNotifier::activated, this, [this, node] { readNode(node); });
    m_nodes.append(node);
    // A mouse alone: read for its buttons, and no device of the list's.
    if (kind == controllers::NodeKind::None) {
        qInfo("[input] mouse: %s (%s)", qPrintable(name), qPrintable(path));
        return;
    }
    // As the list names a device of several nodes: by its shortest name.
    const auto seen = m_seenAs.constFind(node->key);
    if (seen == m_seenAs.cend() || node->name.size() < seen->name.size())
        m_seenAs.insert(node->key, { node->name, kind == controllers::NodeKind::Keyboard ? QStringLiteral("keyboard")
                                                                                          : QStringLiteral("remote") });
    qInfo("[input] %s: %s (%s, %s)", kind == controllers::NodeKind::Keyboard ? "keyboard" : "remote",
          qPrintable(name), qPrintable(path), qPrintable(node->key));
}

void InputManager::adoptNodeForTest(int fd, const QString &name, bool mouse) {
    addNode(fd, QStringLiteral("test:") + name, name, QStringLiteral("test-") + name,
            mouse ? controllers::NodeKind::None : controllers::NodeKind::Remote, mouse);
    emit controllersChanged();
}

// A mouse's button as its node reports it: an air mouse's OK and Back are
// its left and right. Qt has the click as well, and acts on it (eventFilter()),
// while the window is there to take it. While a video's own process has the
// screen the window is hidden (main.cpp's drawing switch), and Qt gives a
// click no window can take to nobody: OK and Back did nothing in a film
// played with Transparent Background off, and Back, held, didn't close a web
// player's browser. Then the press is acted on from here. Its release lets go
// of what its press began wherever it is seen first, here or in Qt's own
// event.
void InputManager::nodeClick(Qt::MouseButton button, bool press) {
    const HeldInput held{ mouseSource(), int(button) };
    if (!press) {
        if (m_heldInputs.contains(held))
            releaseAction(m_heldInputs.take(held));
        return;
    }
    // Not twice: a press Qt took a moment before the window went.
    const bool hidden = m_window && !m_window->isVisible();
    const bool forPlayer = m_playerTakesBack && m_playerTakesBack();
    if (!hidden || !(forPlayer || browserActions()) || m_heldInputs.contains(held))
        return;
    clickActs(button, true);
}

void InputManager::readNode(Node *node) {
    struct input_event ev;
    for (;;) {
        const ssize_t n = ::read(node->fd, &ev, sizeof(ev));
        if (n != ssize_t(sizeof(ev))) {
            if (n < 0 && errno == EINTR)
                continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
                return;   // drained
            // EOF or a hard error (ENODEV once the device is unplugged): tear
            // the notifier down, or it keeps firing on the dead fd and
            // busy-spins the event loop.
            qInfo("[input] %s gone (%s)", qPrintable(node->name), qPrintable(node->path));
            closeNode(node);
            emit controllersChanged();
            return;
        }
        if (ev.type != EV_KEY || ev.value == 2)   // ignore autorepeat and non-key events
            continue;
        if (node->mouse) {
            const Qt::MouseButton clicked = ev.code == BTN_LEFT ? Qt::LeftButton
                                          : ev.code == BTN_RIGHT ? Qt::RightButton
                                          : ev.code == BTN_MIDDLE ? Qt::MiddleButton : Qt::NoButton;
            if (clicked != Qt::NoButton) {
                nodeClick(clicked, ev.value == 1);
                continue;
            }
        }
        // A mouse alone: nothing else of it is read.
        if (node->kind == controllers::NodeKind::None)
            continue;
        if (!node->consumer) {
            // Qt has the key too, and acts on it (eventFilter()); this only
            // says whose it is.
            if (ev.value == 1)
                m_keySources.pressed(node->key, ev.code, m_clock.elapsed());
            continue;
        }

        // Let go: it ends what its press began, captured or bound anew since,
        // or the key its press went to the views as.
        const HeldInput button{ node->path, ev.code };
        if (ev.value == 0) {
            if (captureReleased(button))
                continue;
            releaseAction(m_heldInputs.take(button));
            if (const int qtKey = m_postedKeys.take(button))
                postKey(qtKey, QEvent::KeyRelease, false);
            continue;
        }
        const int extendedId = kEvdevKeyBase + ev.code;
        noteController(node->key);
        // A press taken here, reported to a wait or acted on, is this node's
        // alone: Qt may have a copy of it too, as libinput takes such a node
        // for a keyboard, and eventFilter() drops that (m_consumerTaken).
        // A wait for a press, every keyboard's or this one's: the button is
        // reported, never acted on.
        const bool all = capturing(allKeys());
        if (all || capturing(node->key)) {
            m_consumerTaken.pressed(node->key, ev.code, m_clock.elapsed());
            capturePressed(button, all ? allKeys() : node->key, QString::number(extendedId), evdevKeyName(ev.code));
            continue;
        }

        const Action a = keyActionOn(node->key, extendedId);
        if (a == Action::None) {
            // A remote's volume keys: a step of the player's volume at each
            // press, however long the key seems held. Such a node's release
            // can come late, or not until the next key (a radio remote's
            // lost report), and a key held for its repeats (eventFilter())
            // then ran the volume to its end from one press. Qt's copy of
            // the press, its repeats and its release go no further.
            const QString volume = volumeKeyForEvdev(ev.code);
            if (!volume.isEmpty()) {
                m_consumerTaken.pressed(node->key, ev.code, m_clock.elapsed());
                emit mpvKeyRequested(volume, false);
                continue;
            }
            // A button no action takes goes to the views as the key it is,
            // where they act on one (the channel keys, which Qt's keymap has
            // no key for): once per press, with its release, and Qt's copy,
            // where it has one, goes no further.
            const int qtKey = qtKeyForEvdev(ev.code);
            if (qtKey) {
                m_consumerTaken.pressed(node->key, ev.code, m_clock.elapsed());
                m_postedKeys.insert(button, qtKey);
                postKey(qtKey, QEvent::KeyPress, false);
            }
            continue;
        }
        m_consumerTaken.pressed(node->key, ev.code, m_clock.elapsed());
        m_heldInputs.insert(button, a);
        m_lastActionBy.insert(int(a), extendedId);
        pressFrom(QStringLiteral("keyboard"), a, browserReads(a, ev.code));
    }
}

// The key a button is to the views, where they act on it and nothing in
// Settings → Controls takes it: a TV remote's channel keys and page keys,
// which step through a folder's films during a video, and its Home, which
// closes a web player's browser. For a Consumer
// Control node's button (readNode()), and for a key of a keyboard node that
// Qt has no symbol for (eventFilter(): libinput's keymap has none for the
// channel keys).
int InputManager::qtKeyForEvdev(int linuxCode) {
    switch (linuxCode) {
    case KEY_CHANNELUP:   return Qt::Key_ChannelUp;
    case KEY_CHANNELDOWN: return Qt::Key_ChannelDown;
    case KEY_PAGEUP:      return Qt::Key_PageUp;
    case KEY_PAGEDOWN:    return Qt::Key_PageDown;
    case KEY_HOMEPAGE:    return Qt::Key_HomePage;
    default:              return 0;
    }
}

// A Consumer Control node's volume keys, as mpv's names for them
// (mpvKeyForMediaEvent()'s): readNode() steps the volume once per press.
QString InputManager::volumeKeyForEvdev(int linuxCode) {
    switch (linuxCode) {
    case KEY_VOLUMEUP:   return QStringLiteral("VOLUME_UP");
    case KEY_VOLUMEDOWN: return QStringLiteral("VOLUME_DOWN");
    default:             return QString();
    }
}

// What the nodes have read so far, before the key event in hand is looked at:
// the kernel gives a key to every reader of its node at once, so the press Qt
// reports is in the node's queue by now. A Consumer Control node's press is
// acted on as it is read.
void InputManager::drainNodes() {
    const QList<Node *> nodes = m_nodes;
    for (Node *node : nodes) {
        if (m_nodes.contains(node))
            readNode(node);
    }
}

void InputManager::closeNode(Node *node) {
    m_nodes.removeOne(node);
    // Gone, its releases may never be read: what it holds is let go here.
    releaseHeld(node->path);
    const QString key = node->key;
    if (std::none_of(m_nodes.cbegin(), m_nodes.cend(), [&key](const Node *n) { return n->key == key; })) {
        m_keySources.forget(key);
        m_consumerTaken.forget(key);
    }
    if (node->notifier) {
        node->notifier->setEnabled(false);
        node->notifier->deleteLater();
    }
    ::close(node->fd);
    delete node;
}
#endif

// Display name for a Consumer Control button (extendedId - kEvdevKeyBase is
// the raw Linux KEY_* code). Covers the codes an ordinary remote is likely to
// send; anything else falls back to "Button <code>" rather than nothing.
QString InputManager::evdevKeyName(int linuxCode) {
#ifndef Q_OS_LINUX
    // The Consumer Control evdev path only exists on Linux (see
    // scanNodes()); nothing ever stores a code in this range
    // on other platforms, but the function still has to compile everywhere.
    return QStringLiteral("Button %1").arg(linuxCode);
#else
    switch (linuxCode) {
    case KEY_OK:          return QStringLiteral("OK");
    case KEY_HOMEPAGE:    return QStringLiteral("Home");
    case KEY_BACK:        return QStringLiteral("Back");
    case KEY_MENU:        return QStringLiteral("Menu");
    case KEY_INFO:        return QStringLiteral("Info");
    case KEY_EXIT:        return QStringLiteral("Exit");
    case KEY_SEARCH:      return QStringLiteral("Search");
    case KEY_WWW:         return QStringLiteral("WWW");
    case KEY_MAIL:        return QStringLiteral("Mail");
    case KEY_RED:         return QStringLiteral("Red");
    case KEY_GREEN:       return QStringLiteral("Green");
    case KEY_YELLOW:      return QStringLiteral("Yellow");
    case KEY_BLUE:        return QStringLiteral("Blue");
    case KEY_ZOOMIN:      return QStringLiteral("Zoom In");
    case KEY_ZOOMOUT:     return QStringLiteral("Zoom Out");
    case KEY_ZOOMRESET:   return QStringLiteral("Zoom Reset");
    case KEY_PLAY:        return QStringLiteral("Play");
    case KEY_PLAYPAUSE:   return QStringLiteral("Play/Pause");
    case KEY_PAUSE:       return QStringLiteral("Pause");
    case KEY_STOP:        return QStringLiteral("Stop");
    case KEY_REWIND:      return QStringLiteral("Rewind");
    case KEY_FASTFORWARD: return QStringLiteral("Fast Forward");
    case KEY_NEXTSONG:    return QStringLiteral("Next");
    case KEY_PREVIOUSSONG:return QStringLiteral("Previous");
    case KEY_RECORD:      return QStringLiteral("Record");
    case KEY_VOLUMEUP:    return QStringLiteral("Volume Up");
    case KEY_VOLUMEDOWN:  return QStringLiteral("Volume Down");
    case KEY_MUTE:        return QStringLiteral("Mute");
    case KEY_CHANNELUP:   return QStringLiteral("Channel Up");
    case KEY_CHANNELDOWN: return QStringLiteral("Channel Down");
    case KEY_PAGEUP:      return QStringLiteral("Page Up");
    case KEY_PAGEDOWN:    return QStringLiteral("Page Down");
    case KEY_BUTTONCONFIG:return QStringLiteral("Tools");
    case KEY_CONFIG:      return QStringLiteral("Config");
    case KEY_SELECT:      return QStringLiteral("Select");
    case KEY_POWER:       return QStringLiteral("Power");
    case KEY_SLEEP:       return QStringLiteral("Sleep");
    default:              return QStringLiteral("Button %1").arg(linuxCode);
    }
#endif
}

// input.cfg watched where it is: a file the watcher has dropped (replaced,
// removed) is watched again once one is there.
void InputManager::watchCfg() {
    const QString path = m_dataRoot + "/input.cfg";
    if (QFileInfo::exists(path) && !m_watcher.files().contains(path))
        m_watcher.addPath(path);
}

void InputManager::onCfgMaybeChanged(const QString &path) {
    watchCfg();
    const QString file = m_dataRoot + "/input.cfg";
    const QFileInfo cfg(file);
    const QDateTime modified = cfg.exists() ? cfg.lastModified() : QDateTime();
    // The folder changes with any file in it, so there the time says whether
    // input.cfg did; the file's own change always counts (two saves within
    // the clock's tick share a time).
    if (path != file && modified == m_cfgLastModified)
        return;
    m_cfgLastModified = modified;
    qInfo("[input] input.cfg changed — reloading mapping");
    rebuildMapping();
    emit controllersChanged();   // the pads' pages show their maps
}

// ── Input → action → synthesized key event ───────────────────────────────────

// Footer labels follow the controller last touched, so swapping between e.g.
// an Xbox pad and an 8BitDo keeps the face-button labels truthful.
void InputManager::noteActiveController(SDL_JoystickID which) {
    if (which == m_lastActiveController)
        return;
    m_lastActiveController = which;
    updateHints();
}

// When Steam Input is active it presents a virtual pad (Steam's) for each real
// pad it takes over: on the Steam Deck, the built-in pad; on a desktop running
// Steam, the pads attached. The real pad echoes each press with ~0.5s of lag,
// so one physical press registers twice. The virtual pad is the low-latency one
// to use (it's also the device Gaming Mode drives), so the real pads it stands
// in for are left out: by vendor and product where Steam says which pad each
// virtual one is (standsInFor()), every other pad where one doesn't. A pad
// Steam doesn't take over (none stands in for it) stays. With no virtual pad
// (Steam not running), nothing is left out. Recomputed on connect/disconnect.
// A pad left out lets go of what it held, as its releases are no longer heard.
void InputManager::recomputeSuppressedDevices() {
    const QSet<SDL_JoystickID> before = m_suppressedDevices;
    m_suppressedDevices.clear();
    bool hasVirtual = false;
    bool unknown = false;
    QSet<quint32> standIns;
    for (SDL_GameController *gc : std::as_const(m_controllers)) {
        if (!isSteamVirtualPad(gc))
            continue;
        hasVirtual = true;
        quint16 vendor = 0, product = 0;
        if (standsInFor(gc, &vendor, &product))
            standIns.insert(quint32(vendor) << 16 | product);
        else
            unknown = true;
    }
    if (!hasVirtual)
        return;
    for (auto it = m_controllers.cbegin(); it != m_controllers.cend(); ++it) {
        if (isSteamVirtualPad(it.value()))
            continue;
        SDL_Joystick *joystick = SDL_GameControllerGetJoystick(it.value());
        const quint32 model = quint32(SDL_JoystickGetVendor(joystick)) << 16 | SDL_JoystickGetProduct(joystick);
        if (unknown || standIns.contains(model))
            m_suppressedDevices.insert(it.key());
    }
    for (const SDL_JoystickID id : std::as_const(m_suppressedDevices)) {
        if (!before.contains(id))
            letGoOfPad(id);
    }
}

// A pad's input goes by its own map (m_pads). While its page waits for a
// press (captureController()), a press is reported instead. A release lets go
// of what its press began (m_heldInputs), whatever the button does by then.
void InputManager::handleButton(SDL_JoystickID which, Uint8 button, bool pressed) {
    if (m_suppressedDevices.contains(which))
        return;
    const auto pad = m_pads.constFind(which);
    if (pad == m_pads.constEnd())
        return;
    const HeldInput input{ padSource(which), button };
    const QString token = buttonToken(button);
    if (pressed)
        pressPadInput(which, input, token, pad->buttons.value(button, Action::None));
    else
        releasePadInput(which, input, token);
}

// A pad's input pressed, a button or an axis pushed (its token), and the
// action its map gives it: nothing for one held through a game; reported to
// its page's wait; held back for Cabinet Lock's unlock buttons; else acted on.
void InputManager::pressPadInput(SDL_JoystickID which, const HeldInput &input, const QString &token, Action a) {
    if (heldThroughGame(which, a, token)) {
        m_heldThroughHandoff.insert(input);
        return;
    }
    const QString key = m_pads.value(which).key;
    noteController(key);
    if (capturing(key)) {
        capturePressed(input, key, token, padInputLabel(m_pads.value(which), token));
        return;
    }
    if (unlockPress(padInputId(which, token), m_unlockCapture ? padInputName(which, token) : QString(), input,
                    isDirectional(a), [this, which, input, token, a] { actOnPadPress(which, input, token, a); }))
        return;
    actOnPadPress(which, input, token, a);
}

// A pad's input let go: the answer to its page's wait, nothing for one held
// through a game, Cabinet Lock's, the coin key's release, or the release of
// the action its press began, whatever the input does by then.
void InputManager::releasePadInput(SDL_JoystickID which, const HeldInput &input, const QString &token) {
    if (captureReleased(input) || m_heldThroughHandoff.remove(input) || unlockRelease(padInputId(which, token))
            || releaseCoin(input))
        return;
    const Action held = m_heldInputs.take(input);
    if (held != Action::None) {
        noteActiveController(which);
        releaseAction(held);
    }
}

bool InputManager::releaseCoin(const HeldInput &input) {
    if (!m_coinInputs.remove(input))
        return false;
    postKey(kCoinKey, QEvent::KeyRelease, false);
    return true;
}

void InputManager::actOnPadPress(SDL_JoystickID which, const HeldInput &input, const QString &token, Action a) {
    const auto pad = m_pads.constFind(which);
    if (pad == m_pads.constEnd() || m_suppressedDevices.contains(which))
        return;
    // MAME's coin, where the focus takes one: its key, whatever the input
    // is bound to (a button, a trigger, the right stick).
    if (!pad->coin.isEmpty() && token == pad->coin && takesCoin()) {
        noteActiveController(which);
        setLastInputDevice(QStringLiteral("gamepad"));
        m_coinInputs.insert(input);
        postKey(kCoinKey, QEvent::KeyPress, false);
        return;
    }
    if (a == Action::None) {
        // No key comes of it, for the idle tracker and the screen saver to
        // see: a hand on the pad all the same.
        emit pressedForNothing();
        return;
    }
    noteActiveController(which);
    m_heldInputs.insert(input, a);
    m_lastActionBy.insert(int(a), -1);
    pressAction(a);
}

void InputManager::handleAxis(SDL_JoystickID which, Uint8 axis, Sint16 value) {
    if (m_suppressedDevices.contains(which))
        return;
    const auto pad = m_pads.constFind(which);
    if (pad == m_pads.constEnd())
        return;
    const QPair<Action, Action> actions = pad->axes.value(axis, { Action::None, Action::None });
    const HeldInput input{ padSource(which), SDL_CONTROLLER_BUTTON_MAX + axis };

    // Every axis, mapped or not: any can be bound on the pad's page, and
    // moving any finds the pad in the list.
    const qint64 stateKey = axisKey(which, axis);
    const int old = m_axisState.value(stateKey, 0);
    int now = old;
    if (old == 0) {
        if (value >= kAxisEngage)       now = +1;
        else if (value <= -kAxisEngage) now = -1;
    } else if (old > 0) {
        if (value < kAxisRelease)       now = (value <= -kAxisEngage) ? -1 : 0;
    } else {
        if (value > -kAxisRelease)      now = (value >= kAxisEngage) ? +1 : 0;
    }
    if (now == old)
        return;
    if (now == 0)
        m_axisState.remove(stateKey);
    else
        m_axisState.insert(stateKey, now);

    // Only a real engage/release counts as "using" this controller — idle
    // stick jitter must not steal label ownership from the pad in use. A
    // release lets go of what the engage began, as a button's does.
    if (old != 0)
        releasePadInput(which, input, axisToken(axis, old));
    if (now != 0)
        pressPadInput(which, input, axisToken(axis, now), now < 0 ? actions.first : actions.second);
}

void InputManager::pressAction(Action a) {
    if (a == Action::None)
        return;
    pressFrom(QStringLiteral("gamepad"), a);
}

// A press from a device, which the footer's labels then follow: a remote's
// click or Consumer Control button is a keyboard's kind, not the pad's that
// was in use before it.
void InputManager::pressFrom(const QString &device, Action a, bool browserReads) {
    setLastInputDevice(device);
    beginPress(a, browserReads);
}

// Deliver a press and arm the held-direction auto-repeat. Shared by gamepad
// buttons/axes and remapped consumer-control/mouse inputs — the evdev path
// filters out autorepeat (and many remotes never send it), so a held direction
// button repeats through the same timers a held d-pad does. Remapped keyboard
// keys don't come through here: the OS supplies their repeat.
void InputManager::beginPress(Action a, bool browserReads) {
    // Drop a press for an action already held. The Steam Deck reports one
    // physical press from two SDL devices (built-in + Steam Input virtual pad),
    // which would otherwise double every navigation. Genuine repeat still comes
    // from the timers below; a real double-tap alternates held state so both taps
    // register.
    if (m_heldActions.contains(a))
        return;
    m_heldActions.insert(a);
    if (browserReads)
        m_browserReads.insert(a);
    else
        tellBrowser(a, true);

    deliverPress(a, false);

    if (isDirectional(a)) {
        // Most recent direction wins the repeat slot.
        m_heldDirection = a;
        m_repeatTimer.stop();
        m_repeatDelayTimer.start();
    }
}

void InputManager::releaseAction(Action a) {
    if (a == Action::None)
        return;
    // Ignore a release for an action that isn't held — the mirror device's
    // duplicate release, or a stray release with no matching press.
    if (!m_heldActions.remove(a))
        return;
    if (!m_browserReads.remove(a))
        tellBrowser(a, false);
    if (m_heldDirection == a) {
        m_heldDirection = Action::None;
        m_repeatDelayTimer.stop();
        m_repeatTimer.stop();
    }
    // A press that went to mpv over IPC (deliverPress()) may be held down
    // there for its repeats: let go with the button.
    if (windowActive())
        postKey(controllers::actionKey(a), QEvent::KeyRelease, false);
    else
        emit mpvKeysReleased();
}

QString InputManager::padSource(SDL_JoystickID id) {
    return QStringLiteral("pad %1").arg(id);
}

// A pad gone, or no longer listened to (recomputeSuppressedDevices()): what it
// held is let go, no direction left repeating, no stick latched.
void InputManager::letGoOfPad(SDL_JoystickID id) {
    releaseHeld(padSource(id));
    for (auto it = m_axisState.begin(); it != m_axisState.end();)
        it = (it.key() >> 8) == id ? m_axisState.erase(it) : std::next(it);
}

// The actions without which the menus are out of reach: a press on a page
// never takes a controller's last one away.
bool InputManager::essentialAction(Action a) {
    return a == Action::Select || a == Action::Back || a == Action::Up || a == Action::Down;
}

// A controller gone lets go of what its inputs held, for the releases it can
// no longer send.
void InputManager::releaseHeld(const QString &source) {
    // What a wait held of it answers nothing.
    for (auto it = m_capturePresses.begin(); it != m_capturePresses.end();)
        it = it->held.first == source ? m_capturePresses.erase(it) : std::next(it);
    armCaptureStop();
    QList<Action> held;
    for (auto it = m_heldInputs.begin(); it != m_heldInputs.end();) {
        if (it.key().first == source) {
            held << it.value();
            it = m_heldInputs.erase(it);
        } else {
            ++it;
        }
    }
    for (const Action a : std::as_const(held))
        releaseAction(a);
    for (auto it = m_heldThroughHandoff.begin(); it != m_heldThroughHandoff.end();)
        it = it->first == source ? m_heldThroughHandoff.erase(it) : std::next(it);
    const QSet<HeldInput> coins = m_coinInputs;
    for (const HeldInput &coin : coins) {
        if (coin.first == source)
            releaseCoin(coin);
    }
    for (auto it = m_postedKeys.begin(); it != m_postedKeys.end();) {
        if (it.key().first == source) {
            postKey(it.value(), QEvent::KeyRelease, false);
            it = m_postedKeys.erase(it);
        } else {
            ++it;
        }
    }
    // Nor what it pressed of the unlock buttons: held back, it never acts.
    m_heldBack.removeIf([&source](const HeldBack &h) { return h.source == source; });
    if (m_heldBack.isEmpty())
        m_heldBackTimer.stop();
    for (auto it = m_unlockHeld.begin(); it != m_unlockHeld.end();) {
        if (it->first == source) {
            it = m_unlockHeld.erase(it);
            m_unlockTimer.stop();
        } else {
            ++it;
        }
    }
}

// While the Qt window is active, actions become posted key events into QML.
// When it isn't — fullscreen mpv owns OS focus on macOS, and a deactivated
// QQuickWindow has no activeFocusItem for key events to land on — actions go
// straight to mpv over IPC instead, mirroring what the Player views' key
// forwarding does on platforms where the window stays active (RPi/EGLFS).
// When mpv isn't running either, sendKey is a no-op, so background presses
// while the user is in another app do nothing — same as keyboard.
void InputManager::deliverPress(Action a, bool autoRepeat, bool byWheel) {
    if (isDirectional(a) && !byWheel)
        emit arrowPressed();
    // Back while a video has the screen: the player's, whatever the window
    // and its views are doing (setBackTaker()).
    const bool players = a == Action::Back && backIsThePlayers(QStringLiteral("a button"));
    if (windowActive() && !players)
        postKey(controllers::actionKey(a), QEvent::KeyPress, autoRepeat);
    else
        emit mpvKeyRequested(controllers::actionMpvKey(a), autoRepeat);
}

void InputManager::setBackTaker(std::function<bool()> takes) {
    m_playerTakesBack = std::move(takes);
}

bool InputManager::backIsThePlayers(const QString &from) {
    if (!m_playerTakesBack || !m_playerTakesBack())
        return false;
    qInfo("[input] back (%s) while a video has the screen: to its player", qPrintable(from));
    return true;
}

void InputManager::noteKeyToViews(const QString &name) {
    QString holder = QStringLiteral("no item");
    if (const QQuickItem *item = m_window ? m_window->activeFocusItem() : nullptr) {
        holder = QString::fromLatin1(item->metaObject()->className());
        if (const QQmlContext *context = qmlContext(item))
            holder += QStringLiteral(" of ") + context->baseUrl().fileName();
    }
    const QString said = name + QLatin1Char('|') + holder;
    if (m_keysToViewsSaid.contains(said))
        return;
    m_keysToViewsSaid.insert(said);
    qInfo("[input] %s goes to the views while a video has the screen: the keys are with %s",
          qPrintable(name), qPrintable(holder));
}

// A key that stood for an action (eventFilter()) let go: the action's key is
// let go too, as a view that acts on the release (the Arcade screen's select)
// waits for it, and as mpv does for a key it holds down for its repeats
// (MpvController::sendKey). A key isn't held as a pad's button is
// (m_heldActions): the system repeats it itself.
void InputManager::deliverRelease(Action a, bool autoRepeat) {
    if (windowActive())
        postKey(controllers::actionKey(a), QEvent::KeyRelease, autoRepeat);
    else if (!autoRepeat)
        emit mpvKeysReleased();
}

void InputManager::onRepeatDelayElapsed() {
    if (m_heldDirection == Action::None)
        return;
    onRepeatTick();
    m_repeatTimer.start();
}

void InputManager::onRepeatTick() {
    if (m_heldDirection == Action::None)
        return;
    if (!m_browserReads.contains(m_heldDirection))
        tellBrowser(m_heldDirection, true);
    deliverPress(m_heldDirection, true);
}

void InputManager::tellBrowser(Action a, bool pressed) {
    if (browserActions())
        emit browserAction(controllers::actionName(a), pressed);
}

bool InputManager::browserReads(Action a, int linuxCode) {
#ifdef Q_OS_LINUX
    switch (linuxCode) {
    case KEY_UP:      return a == Action::Up;
    case KEY_DOWN:    return a == Action::Down;
    case KEY_LEFT:    return a == Action::Left;
    case KEY_RIGHT:   return a == Action::Right;
    case KEY_ENTER:
    case KEY_KPENTER: return a == Action::Select;
    case KEY_ESC:
    case KEY_BACK:    return a == Action::Back;
    case KEY_SPACE:   return a == Action::PlayPause;
    default:          return false;
    }
#else
    Q_UNUSED(a)
    Q_UNUSED(linuxCode)
    return false;
#endif
}

bool InputManager::typesNothing(const QKeyEvent *ke) {
    switch (ke->key()) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Meta:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
        return false;
    default:
        return ke->text().isEmpty();
    }
}

// A keyboard's key typed where the focus is: into a text field, or into the
// on-screen keyboard's line, which takes a keyboard's letters and holds no
// text field (its typesShift, focusSays()). There only what it types is as
// typed: a remote's keys, F keys and Enter go on doing what they are bound to.
bool InputManager::typedThere(const QKeyEvent *ke) const {
    if (textInputHasFocus())
        return true;
    const QString text = ke->text();
    return !text.isEmpty() && text.at(0).isPrint() && focusSays("typesShift");
}

bool InputManager::windowActive() const {
    return m_window && m_window->isActive();
}

// The nearest item round the focus that has the property says.
bool InputManager::focusSays(const char *property) const {
    if (!m_window)
        return false;
    for (const QQuickItem *item = m_window->activeFocusItem(); item; item = item->parentItem()) {
        const QVariant says = item->property(property);
        if (says.isValid())
            return says.toBool();
    }
    return false;
}

bool InputManager::takesCoin() const {
    return windowActive() && focusSays("takesCoin");
}

// Post to the root QQuickWindow, not QGuiApplication::focusWindow(): Qt Quick
// delivers posted key events to the window's activeFocusItem even when the
// window has no OS-level focus, which is exactly the state during fullscreen
// mpv playback on macOS.
void InputManager::postKey(int qtKey, QEvent::Type type, bool autoRepeat) {
    if (!m_window)
        return;
    QCoreApplication::postEvent(
        m_window,
        new QKeyEvent(type, qtKey, Qt::NoModifier,
                      kSyntheticScanCode, 0, 0, QString(), autoRepeat));
}

bool InputManager::isDirectional(Action a) {
    return a == Action::Up || a == Action::Down || a == Action::Left || a == Action::Right;
}

QString InputManager::buttonLabel(const QString &key, const QString &token) const {
    if (!controllers::isPadKey(key))
        return QString();
    return padInputLabel(padOf(key, m_seenAs.value(key).name), token);
}

bool InputManager::padHas(const QString &key, const QString &token) const {
    return m_seenShapes.value(key, controllers::fullPadShape()).has(token);
}

QString InputManager::padInputLabel(const Pad &pad, const QString &token) const {
    int button = -1, axis = -1, sign = 0;
    if (parsePadInput(token, &button, &axis, &sign) && sign == 0)
        return padLabel(m_labelOverrides, pad.labels, token, button);
    return controllers::inputLabel(pad.labels, token);
}

QString InputManager::keyDisplayName(int qtKey) const {
    if (qtKey == 0)
        return QString();
    if (qtKey >= kMouseButtonBase)
        return mouseButtonName(qtKey - kMouseButtonBase);
    if (qtKey >= kEvdevKeyBase)
        return evdevKeyName(qtKey - kEvdevKeyBase);
    return QKeySequence(qtKey).toString(QKeySequence::NativeText);
}

QString InputManager::mouseButtonName(int qtButton) {
    switch (Qt::MouseButton(qtButton)) {
    case Qt::LeftButton:    return QStringLiteral("Mouse: Left Click");
    case Qt::RightButton:   return QStringLiteral("Mouse: Right Click");
    case Qt::MiddleButton:  return QStringLiteral("Mouse: Middle Click");
    case Qt::BackButton:    return QStringLiteral("Mouse: Back");
    case Qt::ForwardButton: return QStringLiteral("Mouse: Forward");
    default:                return QStringLiteral("Mouse Button %1").arg(qtButton);
    }
}

// HID media keys are a separate concern from navigation actions — they always
// target mpv, never QML — so they bypass the Action enum and map straight to the
// canonical mpv key names mpv-media-keys.lua binds.
QString InputManager::mpvKeyForMediaEvent(const QKeyEvent *ke) {
    switch (ke->key()) {
    case Qt::Key_VolumeUp:              return QStringLiteral("VOLUME_UP");
    case Qt::Key_VolumeDown:            return QStringLiteral("VOLUME_DOWN");
    case Qt::Key_VolumeMute:            return QStringLiteral("MUTE");
    case Qt::Key_MediaTogglePlayPause:
    case Qt::Key_MediaPlay:
    case Qt::Key_MediaPause:            return QStringLiteral("PLAYPAUSE");
    case Qt::Key_MediaStop:             return QStringLiteral("STOP");
    case Qt::Key_MediaNext:             return QStringLiteral("NEXT");
    case Qt::Key_MediaPrevious:         return QStringLiteral("PREV");
    case Qt::Key_AudioForward:          return QStringLiteral("FORWARD");
    case Qt::Key_AudioRewind:           return QStringLiteral("REWIND");
    default:                            return QString();
    }
}

// A key's part in Cabinet Lock's unlock buttons, as a pad's input's (see
// unlockPress()): a key held back goes on later as a replay of it
// (replayKey()), and what comes before that replay is in goes after it
// (eventFilter()), so that the views have the keys in the order they came.
std::optional<bool> InputManager::unlockKey(const QKeyEvent *ke, int id, const QString &device) {
    // A page waiting for a key of its own has it as it is.
    if (capturing(allKeys()) || capturing(device))
        return std::nullopt;
    const QString input = QStringLiteral("key/%1").arg(id);
    // Its repeats wait with its press, and go nowhere while new unlock
    // buttons are chosen.
    if (ke->isAutoRepeat())
        return m_unlockCapture || heldBack(input) ? std::optional<bool>(true) : std::nullopt;
    if (ke->type() == QEvent::KeyRelease) {
        if (!unlockRelease(input))
            return std::nullopt;
        m_capturedKeys.remove(ke->key());
        return true;
    }
    if (m_unlockCapture) {
        // Swallowed till let go, should the wait end first (m_capturedKeys).
        m_capturedKeys.insert(ke->key());
        unlockPress(input, keyDisplayName(id), { keySource(), ke->key() }, false, {});
        return true;
    }
    // Typed into a text field or the on-screen keyboard, it is as typed.
    if (!watchingUnlock() || (m_unlockInputs.contains(input) && typedThere(ke)))
        return std::nullopt;
    const std::shared_ptr<QKeyEvent> copy(ke->clone());
    if (unlockPress(input, QString(), { keySource(), ke->key() }, isDirectional(keyActionOn(device, id)),
                    [this, copy, device] { replayKey(*copy, device); }))
        return true;
    return std::nullopt;
}

void InputManager::replayKey(const QKeyEvent &ke, const QString &device) {
    if (!m_window)
        return;
    m_replayDevices.append(device);
    QCoreApplication::postEvent(m_window, new QKeyEvent(ke.type(), ke.key(), ke.modifiers(), ke.nativeScanCode(),
                                                        kReplayVirtualKey, ke.nativeModifiers(), ke.text(),
                                                        ke.isAutoRepeat(), quint16(ke.count())));
}

// A mouse's button pressed or let go, from Qt's event or, while the window
// can take none, from the mouse's node (nodeClick()): whether it was taken,
// reported to a wait or acted on as what it does.
bool InputManager::clickActs(Qt::MouseButton pressed, bool isPress) {
    const int extendedId = kMouseButtonBase + int(pressed);
    // Its release lets go of what its press began, as a pad's does.
    const HeldInput button{ mouseSource(), int(pressed) };
    if (!isPress && captureReleased(button))
        return true;
    if (!isPress && m_heldInputs.contains(button)) {
        releaseAction(m_heldInputs.take(button));
        return true;
    }

    if (capturing(allKeys())) {
        if (isPress)
            capturePressed(button, allKeys(), QString::number(extendedId), keyDisplayName(extendedId));
        return true;
    }

    const Action does = keyActionOn(QString(), extendedId);
    if (does != Action::None) {
        if (isPress) {
            m_heldInputs.insert(button, does);
            m_lastActionBy.insert(int(does), extendedId);
            // The browser has a click itself, the left button's.
            pressFrom(QStringLiteral("keyboard"), does, pressed == Qt::LeftButton);
        }
        return true;
    }
    return false;
}

// ── Active-device tracking & footer hints ─────────────────────────────────────

bool InputManager::eventFilter(QObject *obj, QEvent *event) {
    const QEvent::Type type = event->type();
    if (type == QEvent::Wheel)
        return wheelTurned(obj, static_cast<const QWheelEvent *>(event));

    // Some remotes wire their center/OK button as a literal mouse click (see
    // scanNodes()'s comment for the sibling-devices story): an air mouse's OK
    // is a left click while its pointer is on.
    // Qt still delivers that as an ordinary QMouseEvent regardless of what
    // libinput thinks the device is, so no raw evdev reader is needed here,
    // just the same remap table and capture signal as everything else, and
    // left and right as Select / OK and Back where nothing else is bound to
    // them (defaultKeyAction()), on a desktop as on the console.
    if (type == QEvent::MouseButtonPress || type == QEvent::MouseButtonDblClick
        || type == QEvent::MouseButtonRelease) {
        const auto *me = static_cast<QMouseEvent *>(event);
        // A fast second press arrives as DblClick instead of Press — for a
        // remapped button it must count as a press, or every other click
        // leaks into the UI as a real one.
        return clickActs(me->button(), type != QEvent::MouseButtonRelease);
    }

    if (type != QEvent::KeyPress && type != QEvent::KeyRelease)
        return false;
    // A key goes through these in turn: each keeps it from the views (true),
    // lets it go on to them (false), or leaves it to the next (nullopt). The
    // order is what they are worth to one another: a press a Consumer Control
    // node took never reaches the rest; Right Shift is Back before a wait
    // can take it, so that it still cancels the wait; Cabinet Lock's unlock
    // buttons go before a wait's keys and the extra keys; a page waiting for
    // a press takes a key before its extra key's action could; an extra key's
    // action goes before Back is the player's; the views have what is left.
    using KeyStage = std::optional<bool> (InputManager::*)(const KeyIn &);
    static constexpr KeyStage kKeyStages[] = {
        &InputManager::keyTakenByNode,
        &InputManager::keyFromKeyboard,
        &InputManager::oneShotKeyHeld,
        &InputManager::rightShiftKey,
        &InputManager::unlockButtonKey,
        &InputManager::keyTakenByWait,
        &InputManager::keyForWait,
        &InputManager::extraKey,
        &InputManager::backKeyForPlayer,
        &InputManager::unnamedKey,
        &InputManager::mediaKey,
        &InputManager::keyToViews,
    };
    const KeyIn key = keyIn(obj, static_cast<const QKeyEvent *>(event));
    for (const KeyStage stage : kKeyStages) {
        if (const std::optional<bool> taken = (this->*stage)(key))
            return *taken;
    }
    return false;
}

// The mouse wheel: each notch up or down is Up or Down, pressed and let go
// as a key is. Taken at the window, which Qt Quick would hand it on from
// to the items under the pointer; none of them scrolls by the wheel.
bool InputManager::wheelTurned(QObject *obj, const QWheelEvent *event) {
    if (!obj || !obj->isWindowType())
        return false;
    if (capturing(allKeys()))
        return true;
    m_wheelTurn += event->angleDelta().y();
    while (qAbs(m_wheelTurn) >= 120) {
        const Action a = m_wheelTurn > 0 ? Action::Up : Action::Down;
        m_wheelTurn += a == Action::Up ? -120 : 120;
        // Delivered as a keyboard's key is, apart from what a pad holds
        // (m_heldActions): a notch while a pad's direction was held used
        // to end that hold and swallow the pad's own release.
        setLastInputDevice(QStringLiteral("keyboard"));
        deliverPress(a, false, true);
        deliverRelease(a, false);
    }
    return true;
}

InputManager::KeyIn InputManager::keyIn(QObject *obj, const QKeyEvent *ke) {
    KeyIn key{ ke, ke->type(), obj && obj->isWindowType(), ke->nativeScanCode() == kSyntheticScanCode };
    // A key held back for the unlock buttons, now given the views
    // (replayKey()): as real as it was, its keyboard the one it had.
    key.replay = !key.synthetic && ke->nativeVirtualKey() == kReplayVirtualKey;
    key.id = keyId(ke);

    // Whose key it is, from the keyboards' nodes (scanNodes()): worked out
    // where a real key event comes in, at its window, and not again for the
    // items it then goes on to, which see it through this filter too. A
    // Consumer Control node's press that readNode() took (acted on, or
    // reported to a wait) is that node's alone, and Qt's copy of it goes no
    // further (keyTakenByNode()).
    if (key.replay && key.atWindow && !m_replayDevices.isEmpty())
        key.device = m_replayDevices.takeFirst();
#ifdef Q_OS_LINUX
    if (!key.synthetic && !key.replay && key.atWindow && !m_nodes.isEmpty()) {
        drainNodes();
        key.device = whoseKey(m_keySources, ke, m_clock.elapsed());
        if (key.type == QEvent::KeyPress && !ke->isAutoRepeat())
            noteController(key.device);
        key.takenByNode = key.device.isEmpty() && !whoseKey(m_consumerTaken, ke, m_clock.elapsed()).isEmpty();
    }
#endif
    return key;
}

std::optional<bool> InputManager::keyTakenByNode(const KeyIn &key) {
    return key.takenByNode ? std::optional<bool>(true) : std::nullopt;
}

std::optional<bool> InputManager::keyFromKeyboard(const KeyIn &key) {
    if (key.type == QEvent::KeyPress && !key.synthetic)
        setLastInputDevice(QStringLiteral("keyboard"));
    return std::nullopt;
}

// Back, Select and Play/Pause held (or let go late): the first press
// only (isOneShotKey). Typing in a text field still repeats them.
std::optional<bool> InputManager::oneShotKeyHeld(const KeyIn &key) {
    if (key.ke->isAutoRepeat() && isOneShotKey(key.id) && !textInputHasFocus())
        return true;
    return std::nullopt;
}

// Right shift acts as Back so the keyboard works one-handed: reuse the
// gamepad Back path, which posts Escape into QML — or sends ESC to mpv
// over IPC when fullscreen mpv holds OS focus and the window can't take
// key events. The bare Shift event is consumed; no view binds Key_Shift.
//
// Known gap: during fullscreen playback on macOS the keyboard goes to
// mpv, not us, and mpv can't bind a bare modifier — so right shift only
// works in the player on platforms where the app keeps the keyboard
// (RPi/EGLFS). Same asymmetry as gamepads, minus their SDL workaround.
// While a text field is focused, let Right Shift behave as an ordinary
// modifier so the user can type shifted characters (e.g. ':' in a server
// URL); only repurpose it as Back when nothing editable has focus. The
// on-screen keyboard is typed on too, a keyboard's letters going into its
// line, and holds no text field: it says so with a typesShift property
// (focusSays()), or Right Shift closed it and lost what was typed. Falling
// through (no return) lets the bare Shift event reach QML, where it's a
// harmless no-op until the next character key arrives with the modifier.
std::optional<bool> InputManager::rightShiftKey(const KeyIn &key) {
    if (key.ke->key() != Qt::Key_Shift || !isRightShift(key.ke) || textInputHasFocus()
        || focusSays("typesShift"))
        return std::nullopt;
    if (!key.ke->isAutoRepeat()) {
        if (key.type == QEvent::KeyPress)
            deliverPress(Action::Back, false);
        else
            deliverRelease(Action::Back, false);
    }
    return true;
}

// Cabinet Lock's unlock buttons (unlockKey()), where a real key comes in,
// at its window; and after the keys replayed that haven't come in yet.
std::optional<bool> InputManager::unlockButtonKey(const KeyIn &key) {
    if (key.synthetic || key.replay || !key.atWindow)
        return std::nullopt;
    if (const std::optional<bool> taken = unlockKey(key.ke, key.id, key.device))
        return taken;
    if (!m_replayDevices.isEmpty() && m_window) {
        replayKey(*key.ke, key.device);
        return true;
    }
    return std::nullopt;
}

// A key a wait took (keyForWait()) stays swallowed until it is let go:
// held, its repeats would act as what it has just been given. A press anew
// means its release went missing.
std::optional<bool> InputManager::keyTakenByWait(const KeyIn &key) {
    if (key.synthetic || !m_capturedKeys.contains(key.ke->key()))
        return std::nullopt;
    if (key.type == QEvent::KeyPress && !key.ke->isAutoRepeat()) {
        m_capturedKeys.remove(key.ke->key());
        return std::nullopt;
    }
    if (key.type == QEvent::KeyRelease && !key.ke->isAutoRepeat()) {
        m_capturedKeys.remove(key.ke->key());
        // Let go: the wait's answer, if it wasn't held to stop it.
        captureReleased({ keySource(), key.id });
    }
    return true;
}

// A wait for a press of every keyboard and remote (captureController()
// with allKeys): every real key is swallowed and reported instead of
// reaching QML. Going through the signals rather than key delivery is
// what lets an already-remapped key be taken as itself — the remap
// stage after it (extraKey()) would otherwise consume it and hand the page
// its action's default key. Comes after the right-shift stage so that
// alias still cancels the wait via its normal Back path.
// The same for one keyboard's or remote's page: its keys are reported,
// everyone else's go on as usual.
std::optional<bool> InputManager::keyForWait(const KeyIn &key) {
    const QString waiting = capturing(allKeys()) && !key.synthetic ? allKeys()
                          : capturing(key.device)                  ? key.device
                                                                   : QString();
    if (waiting.isEmpty())
        return std::nullopt;
    if (key.type == QEvent::KeyPress && !key.ke->isAutoRepeat()) {
        m_capturedKeys.insert(key.ke->key());
        capturePressed({ keySource(), key.id }, waiting, QString::number(key.id), keyDisplayName(key.id));
    }
    return true;
}

// Custom remote/keyboard remap (Settings → Controls → Keyboards & Remotes): an extra
// physical key that also fires one of the seven actions, delivered the same
// way a gamepad press is: a synthesized key event carrying that action's
// *default* Qt key, so every existing Keys.onPressed handler sees exactly
// what it always has. The default key itself is untouched (this table is
// additive), so remapping can't remove the app's own keyboard controls.
// Skipped for our own synthesized events (nativeScanCode check) so two
// remapped keys can never feed into each other, and skipped while a text
// field has focus, or a letter is typed on the on-screen keyboard
// (typedThere()), so typing a remapped character still works normally
// (the hash miss is checked first — it's cheap, while textInputHasFocus
// is a synchronous input-method query and shouldn't run per keystroke).
// A keyboard's or a remote's own extra keys (its page in Settings →
// Controls) come first, then the ones every keyboard shares. A remote's
// OK that the views don't take for Return (isRemoteOk()) is Select the
// same way.
// While a browser has the screen (browserActions()), whose fields are typed
// in with this keyboard, a key that types nothing keeps its extra action,
// unless the browser does the same with it: a remote's Back given a key of
// its own still holds to close it.
std::optional<bool> InputManager::extraKey(const KeyIn &key) {
    if (key.synthetic)
        return std::nullopt;
    const QKeyEvent *ke = key.ke;
    // What the menus were last worked with (canLoseKey()): a key's own
    // action here, an extra key's below.
    if (key.type == QEvent::KeyPress && !ke->isAutoRepeat() && defaultKeyAction(key.id) != Action::None)
        m_lastActionBy.insert(int(defaultKeyAction(key.id)), key.id);

    Action remapped = key.device.isEmpty() ? Action::None : profileAction(key.device, QString::number(key.id));
    if (remapped == Action::None)
        remapped = m_keyRemap.value(key.id, Action::None);
    if (remapped == Action::None && isRemoteOk(key.id))
        remapped = Action::Select;
    if (remapped == Action::None)
        return std::nullopt;
    const bool toBrowser = browserActions();
    if (toBrowser ? !typesNothing(ke) || browserReads(remapped, int(ke->nativeScanCode()) - 8) : typedThere(ke))
        return std::nullopt;
    // Once per press, as the keys that stand for these by default
    // (isOneShotKey): a held key, or a remote's release that comes
    // late, must not select or go back again and again. A direction
    // repeats, as a held arrow does.
    if (ke->isAutoRepeat() && !isDirectional(remapped))
        return true;
    if (key.type == QEvent::KeyPress && !ke->isAutoRepeat())
        m_lastActionBy.insert(int(remapped), key.id);
    if (toBrowser && (key.type == QEvent::KeyPress || !ke->isAutoRepeat()))
        tellBrowser(remapped, key.type == QEvent::KeyPress);
    if (key.type == QEvent::KeyPress)
        deliverPress(remapped, ke->isAutoRepeat());
    else
        deliverRelease(remapped, ke->isAutoRepeat());
    return true;
}

// Back while a video has the screen (setBackTaker()): the player's at
// once, as the media keys are (mediaKey()), with its repeats and its
// release. By way of the view that has the keys it was the one key that
// could be lost with no way left out of the video. A key bound to
// something else went that way before (extraKey()).
std::optional<bool> InputManager::backKeyForPlayer(const KeyIn &key) {
    if (key.synthetic || defaultKeyAction(key.id) != Action::Back)
        return std::nullopt;
    const QKeyEvent *ke = key.ke;
    if (key.type == QEvent::KeyPress && !ke->isAutoRepeat()) {
        if (backIsThePlayers(QStringLiteral("the ") + keyDisplayName(key.id) + QStringLiteral(" key"))) {
            m_backToPlayer.insert(ke->key());
            emit mpvKeyRequested(ke->key() == Qt::Key_Backspace ? QStringLiteral("BS") : QStringLiteral("ESC"),
                                 false);
            return true;
        }
        m_backToPlayer.remove(ke->key());
    } else if (m_backToPlayer.contains(ke->key())) {
        if (key.type == QEvent::KeyRelease && !ke->isAutoRepeat())
            m_backToPlayer.remove(ke->key());
        return true;
    }
    return std::nullopt;
}

// A key libinput's keymap has no symbol for, known by its scan code (the
// code plus 8): a remote's channel keys from its keyboard node, delivered
// as the keys they are where the views act on them (a Consumer Control
// node's come through readNode()). Linux only.
std::optional<bool> InputManager::unnamedKey(const KeyIn &key) {
#ifdef Q_OS_LINUX
    if (!key.synthetic && key.ke->key() == 0) {
        if (const int qtKey = qtKeyForEvdev(int(key.ke->nativeScanCode()) - 8)) {
            postKey(qtKey, key.type, key.ke->isAutoRepeat());
            return true;
        }
    }
#else
    Q_UNUSED(key)
#endif
    return std::nullopt;
}

// HID media keys drive mpv directly over IPC (sendKey no-ops when mpv isn't
// running, so they're harmless while browsing). Volume keys repeat while
// held; the rest fire once per press so a held key is a single seek/chapter
// jump. On macOS during fullscreen playback mpv holds the keyboard and these
// never reach us — mpv binds the same names natively.
std::optional<bool> InputManager::mediaKey(const KeyIn &key) {
    const QString mpvKey = mpvKeyForMediaEvent(key.ke);
    if (mpvKey.isEmpty())
        return std::nullopt;
    // A keyboard's volume keys (a remote's Consumer Control node's are
    // stepped once per press, readNode()).
    // A held volume key's repeats hold the key down in mpv, which turns
    // the volume at its own pace until the key is let go
    // (MpvController::sendKey): sent as presses, as the keyboard repeats
    // them (every 80 ms on the Pi's console), they queued up in a busy
    // player and the volume went on turning after the finger had come
    // off. Everything else fires once per press. mpvKey is the single
    // source of truth for which key this is.
    const bool isVolume = mpvKey.startsWith(QLatin1String("VOLUME"));
    if (key.type == QEvent::KeyPress) {
        if (!key.ke->isAutoRepeat() || isVolume)
            emit mpvKeyRequested(mpvKey, key.ke->isAutoRepeat());
    } else if (key.type == QEvent::KeyRelease && !key.ke->isAutoRepeat() && isVolume) {
        emit mpvKeysReleased();
    }
    return true;
}

// On to the views. While a video has the screen, which key and who has
// the keys there is worth a line (once each): its player, or the key is
// lost.
std::optional<bool> InputManager::keyToViews(const KeyIn &key) {
    if (!key.synthetic && key.type == QEvent::KeyPress && !key.ke->isAutoRepeat() && key.atWindow
            && m_playerTakesBack && m_playerTakesBack())
        noteKeyToViews(keyDisplayName(key.id));
    if (!key.synthetic && key.type == QEvent::KeyPress && key.atWindow
            && (key.ke->key() == Qt::Key_Up || key.ke->key() == Qt::Key_Down || key.ke->key() == Qt::Key_Left
                || key.ke->key() == Qt::Key_Right))
        emit arrowPressed();
    return false;
}

void InputManager::setLastInputDevice(const QString &device) {
    if (m_lastInputDevice == device)
        return;
    m_lastInputDevice = device;
    emit lastInputDeviceChanged();
    updateHints();
}

// hints drives the footer labels in every view. Keyboard values are the
// keys' own names ([ESC], [ENTER]); gamepad values come from a
// reverse lookup of the map of the pad last touched (enum order puts face
// buttons first), in its labels: input.cfg's for a button, else its style's
// (Settings → Controls, or what the pad says it is). Directional glyphs stay —
// they're d-pad-true on a controller.
void InputManager::updateHints() {
    QVariantMap h;
    h["navigate"]   = QStringLiteral("[▲▼]");
    h["arrows"]     = QStringLiteral("[▲▼◄►]");   // the trees: all four move
    h["change"]     = QStringLiteral("[◄►]");
    h["browse"]     = QStringLiteral("[►]");
    h["left"]       = QStringLiteral("[◄]");   // Camcorder's rows back to the icons
    h["back"]       = QStringLiteral("[ESC]");
    h["select"]     = QStringLiteral("[ENTER]");
    h["play_pause"] = QStringLiteral("[SPACE]");
    // MAME's coin, where the focus takes one (takesCoin()): its key, or a
    // pad's Back button (its Arcade Buttons' Coin).
    h["coin"]       = QStringLiteral("[5]");

    if (m_lastInputDevice == QStringLiteral("gamepad")) {
        auto pad = m_pads.constFind(m_lastActiveController);
        if (pad == m_pads.constEnd())
            pad = m_pads.constBegin();
        const bool known = pad != m_pads.constEnd();
        const QHash<int, Action> &buttons = known ? pad->buttons : m_buttonMap;
        const controllers::LabelStyle style = known ? pad->labels : controllers::LabelStyle::ABelow;
        const auto buttonLabel = [&](Action a) -> QString {
            for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX; ++b) {
                if (buttons.value(b, Action::None) == a) {
                    const QString label = padLabel(m_labelOverrides, style, buttonToken(b), b);
                    if (!label.isEmpty())
                        return "[" + label + "]";
                }
            }
            // Bound to an axis alone (a trigger as Select): named as the
            // pad's page names it.
            if (known) {
                for (auto it = pad->axes.cbegin(); it != pad->axes.cend(); ++it) {
                    const int sign = it->first == a ? -1 : it->second == a ? +1 : 0;
                    if (sign == 0)
                        continue;
                    const QString label = controllers::inputLabel(style, axisToken(it.key(), sign));
                    if (!label.isEmpty())
                        return "[" + label + "]";
                }
            }
            return QString();  // unbound → keep keyboard label
        };
        const QString back = buttonLabel(Action::Back);
        const QString select = buttonLabel(Action::Select);
        const QString playPause = buttonLabel(Action::PlayPause);
        const QString coin = known ? padInputLabel(*pad, pad->coin)
                                   : padLabel(m_labelOverrides, style, buttonToken(SDL_CONTROLLER_BUTTON_BACK),
                                              SDL_CONTROLLER_BUTTON_BACK);
        if (!back.isEmpty())      h["back"]       = back;
        if (!select.isEmpty())    h["select"]     = select;
        if (!playPause.isEmpty()) h["play_pause"] = playPause;
        if (!coin.isEmpty())      h["coin"]       = "[" + coin + "]";
    }

    if (h != m_hints) {
        m_hints = h;
        emit hintsChanged();
    }
}
