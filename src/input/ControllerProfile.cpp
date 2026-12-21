#include "ControllerProfile.h"

#include <QProcessEnvironment>
#include <QRegularExpression>

#include <algorithm>
#include <iterator>
#include <cctype>

#ifdef Q_OS_LINUX
#include <linux/input-event-codes.h>
#endif

namespace controllers {

namespace {

struct Style {
    LabelStyle style;
    const char *name;
    const char *title;
};
const Style kStyles[] = {
    { LabelStyle::Auto,    "auto",    "Auto" },
    { LabelStyle::ABelow,  "a_below", "A below" },
    { LabelStyle::ARight,  "a_right", "A right" },
    { LabelStyle::Shapes,  "shapes",  "Shapes" },
    { LabelStyle::Numbers, "numbers", "Numbers" },
};
// The names an older version wrote in config.json for the same styles.
const struct { const char *name; LabelStyle style; } kOldStyleNames[] = {
    { "xbox",        LabelStyle::ABelow },
    { "nintendo",    LabelStyle::ARight },
    { "playstation", LabelStyle::Shapes },
    { "arcade",      LabelStyle::Numbers },
};

// A pad's buttons and triggers as each style prints them, by input.cfg's
// token: the face buttons by position (a is south), the rest by their place.
// The font has no ✕ ○ □ △: the shapes are spelled as the hints always have.
struct Names {
    const char *token;
    const char *aBelow;
    const char *aRight;
    const char *shapes;
    const char *numbers;
};
const Names kNames[] = {
    { "a",             "A",        "B",        "X",        "1" },
    { "b",             "B",        "A",        "O",        "2" },
    { "x",             "X",        "Y",        "SQ",       "3" },
    { "y",             "Y",        "X",        "TR",       "4" },
    { "leftshoulder",  "LB",       "L",        "L1",       "5" },
    { "rightshoulder", "RB",       "R",        "R1",       "6" },
    { "lefttrigger+",  "LT",       "ZL",       "L2",       "7" },
    { "righttrigger+", "RT",       "ZR",       "R2",       "8" },
    { "back",          "BACK",     "-",        "SELECT",   "COIN" },
    { "start",         "START",    "+",        "START",    "START" },
    { "guide",         "GUIDE",    "HOME",     "HOME",     "MODE" },
    { "leftstick",     "LS",       "LS",       "L3",       "LS" },
    { "rightstick",    "RS",       "RS",       "R3",       "RS" },
    { "misc1",         "SHARE",    "CAPTURE",  "MIC",      "MISC" },
    { "touchpad",      "TOUCHPAD", "TOUCHPAD", "TOUCHPAD", "TOUCHPAD" },
};

// The menus' actions, each with its name in config.json and input.cfg, its
// row's label on a controller's page, the key the views take for it (which
// a pad's press posts), mpv's name for that key (sent to a video that has
// the screen, as the Player views send it to MpvController::sendKey()), and
// what a keyboard's row calls that key.
struct ActionInfo {
    Action action;
    const char *name;
    const char *label;
    int key;
    const char *mpvKey;
    const char *keyName;
};
const ActionInfo kActions[] = {
    { Action::Up,        "up",         "Up",           Qt::Key_Up,     "UP",    "Arrow key" },
    { Action::Down,      "down",       "Down",         Qt::Key_Down,   "DOWN",  "Arrow key" },
    { Action::Left,      "left",       "Left",         Qt::Key_Left,   "LEFT",  "Arrow key" },
    { Action::Right,     "right",      "Right",        Qt::Key_Right,  "RIGHT", "Arrow key" },
    { Action::Select,    "select",     "Select / OK",  Qt::Key_Return, "ENTER", "Enter" },
    { Action::Back,      "back",       "Back",         Qt::Key_Escape, "ESC",   "Esc" },
    { Action::PlayPause, "play_pause", "Play / Pause", Qt::Key_Space,  "SPACE", "Space" },
};
const ActionInfo *infoOf(Action a) {
    const auto it = std::find_if(std::cbegin(kActions), std::cend(kActions),
                                 [a](const ActionInfo &info) { return info.action == a; });
    return it != std::cend(kActions) ? it : nullptr;
}
// Other names an action goes by, which input.cfg has always taken: the
// action's own name is the one written.
const char *const kActionAliases[][2] = { { "playpause", "play_pause" } };

// What a pad's key starts with (padKey()), before its SDL GUID.
const QLatin1String kPadKeyPrefix("pad-");

// How long a press read from a node waits for the key event Qt makes of it.
// Qt's comes at once; this only bounds what a key Qt never delivers leaves.
constexpr qint64 kPressWindowMs = 2000;
constexpr int kMaxPending = 64;

QList<QPair<QString, QString>> &playerVariables() {
    static QList<QPair<QString, QString>> variables;
    return variables;
}

QStringList &ignoredPadList() {
    static QStringList pads;
    return pads;
}

QList<ArcadeBinds> &playerArcadeBinds() {
    static QList<ArcadeBinds> binds;
    return binds;
}

QStringList &padMappingsKept() {
    static QStringList mappings;
    return mappings;
}

const char *const kArcadeNames[kArcadeInputs] = { "1", "2", "3", "4", "5", "6", "7", "8", "coin", "start" };

struct Layout {
    const char *name;
    const char *title;
    const char *inputs[kArcadeInputs];   // none for default and custom
};
const Layout kLayouts[] = {
    // Auto's two rows are Neo Geo 4's and Fighting 6's (arcadeAutoInputs()).
    { "auto",      "Auto",     {} },
    { "default",   "Engine's", {} },
    { "fighting6", "Fighting 6", { "x", "y", "rightshoulder", "a", "b", "righttrigger+",
                                   "leftshoulder", "lefttrigger+", "back", "start" } },
    { "neogeo4",   "Neo Geo 4",  { "a", "b", "x", "y", "leftshoulder", "rightshoulder",
                                   "lefttrigger+", "righttrigger+", "back", "start" } },
    // The consoles' pads, as SDL's database maps them: a NES pad's A and B,
    // and an N64's, by their letters, its C buttons the right stick and its
    // Z LT; a SNES pad's by their places, as OSD/OS reads a Nintendo pad (B
    // south, A east, Y west, X north); a Mega Drive's and a Saturn's A B X Y
    // so, C RT and Z RB, a Saturn's L LB and R LT. A Saturn and an N64 have
    // no Select: Coin is L and Z.
    { "nes",       "NES",        { "b", "a", "", "", "", "", "", "", "back", "start" } },
    { "megadrive", "Mega Drive", { "a", "b", "righttrigger+", "x", "y", "rightshoulder", "", "", "back", "start" } },
    { "snes",      "SNES",       { "x", "y", "leftshoulder", "a", "b", "rightshoulder", "", "", "back", "start" } },
    { "saturn",    "Saturn",     { "x", "y", "rightshoulder", "a", "b", "righttrigger+", "lefttrigger+", "",
                                   "leftshoulder", "start" } },
    { "n64",       "N64",        { "b", "rightx-", "righty-", "a", "righty+", "rightx+", "leftshoulder",
                                   "rightshoulder", "lefttrigger+", "start" } },
    { "custom",    "Custom",     {} },
};

// SDL's game controller buttons by input.cfg's token, as RetroArch binds
// them (SDL_GameControllerButton): the D-pad's are the joystick's.
struct Button {
    const char *token;
    int sdl;
};
const Button kButtons[] = {
    { "a", 0 }, { "b", 1 }, { "x", 2 }, { "y", 3 }, { "back", 4 }, { "guide", 5 }, { "start", 6 },
    { "leftstick", 7 }, { "rightstick", 8 }, { "leftshoulder", 9 }, { "rightshoulder", 10 },
    { "misc1", 15 }, { "paddle1", 16 }, { "paddle2", 17 }, { "paddle3", 18 }, { "paddle4", 19 },
    { "touchpad", 20 },
};
// And the axes that can be a button, pushed: the triggers pressed, the right
// stick either way (SDL_GameControllerAxis, its sign).
struct Axis {
    const char *token;
    const char *bind;
    const char *mame;
};
const Axis kAxes[] = {
    { "lefttrigger+",  "+4", "SLIDER1_NEG_SWITCH" },
    { "righttrigger+", "+5", "SLIDER2_NEG_SWITCH" },
    { "rightx+",       "+2", "ZAXIS_POS_SWITCH" },
    { "rightx-",       "-2", "ZAXIS_NEG_SWITCH" },
    { "righty+",       "+3", "RZAXIS_POS_SWITCH" },
    { "righty-",       "-3", "RZAXIS_NEG_SWITCH" },
};

// The buttons MAME's sdlgame numbers, in its order (its generalbuttons).
const char *const kMameNumbered[] = {
    "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger", "righttrigger",
    "leftstick", "rightstick", "paddle1", "paddle2", "paddle3", "paddle4", "guide", "misc1", "touchpad",
};

// kButtons' and kAxes' tokens in the order the page offers them. Not Guide,
// which shows MAME's menu.
const char *const kArcadeTokens[] = {
    "a", "b", "x", "y", "leftshoulder", "rightshoulder", "lefttrigger+", "righttrigger+", "back", "start",
    "leftstick", "rightstick", "misc1", "paddle1", "paddle2", "paddle3", "paddle4", "touchpad",
    "rightx-", "rightx+", "righty-", "righty+",
};

QString withoutSign(const QString &token) {
    return token.endsWith(QLatin1Char('+')) || token.endsWith(QLatin1Char('-')) ? token.chopped(1) : token;
}

} // namespace

QString arcadeInputName(int index) {
    return index >= 0 && index < kArcadeInputs ? QLatin1String(kArcadeNames[index]) : QString();
}

QString arcadeInputLabel(int index) {
    if (index == kArcadeCoin)
        return QStringLiteral("Coin");
    if (index == kArcadeStart)
        return QStringLiteral("Start");
    return index >= 0 && index < kArcadeInputs ? QStringLiteral("Button %1").arg(index + 1) : QString();
}

QStringList arcadeTokens() {
    QStringList tokens;
    for (const char *token : kArcadeTokens)
        tokens << QLatin1String(token);
    return tokens;
}

bool isArcadeToken(const QString &token) {
    return std::any_of(std::begin(kArcadeTokens), std::end(kArcadeTokens),
                       [&token](const char *t) { return token == QLatin1String(t); });
}

bool PadShape::has(const QString &token) const {
    return inputs.contains(withoutSign(token));
}

PadShape fullPadShape() {
    PadShape shape;
    for (const char *input : { "a", "b", "x", "y", "back", "guide", "start", "leftstick", "rightstick",
                               "leftshoulder", "rightshoulder", "dpup", "dpdown", "dpleft", "dpright",
                               "leftx", "lefty", "rightx", "righty", "lefttrigger", "righttrigger" })
        shape.inputs.insert(QLatin1String(input));
    return shape;
}

QStringList arcadeLayouts() {
    QStringList names;
    for (const Layout &l : kLayouts)
        names << QLatin1String(l.name);
    return names;
}

QString arcadeLayoutTitle(const QString &layout) {
    for (const Layout &l : kLayouts) {
        if (layout == QLatin1String(l.name))
            return QLatin1String(l.title);
    }
    return QStringLiteral("Engine's");
}

QStringList arcadeLayoutInputs(const QString &layout, bool numbered) {
    if (numbered && layout == QLatin1String("fighting6"))
        return arcadeDefaultInputs();
    for (const Layout &l : kLayouts) {
        if (layout != QLatin1String(l.name) || !l.inputs[0])
            continue;
        QStringList inputs;
        for (const char *token : l.inputs)
            inputs << QLatin1String(token);
        return inputs;
    }
    return {};
}

QStringList arcadeDefaultInputs() {
    return arcadeLayoutInputs(QStringLiteral("neogeo4"));
}

QStringList arcadeAutoInputs(bool manyButtons, bool numbered) {
    return arcadeLayoutInputs(manyButtons ? QStringLiteral("fighting6") : QStringLiteral("neogeo4"), numbered);
}

QStringList arcadeActing(QStringList inputs, const PadShape &shape) {
    // Coin's own and Start's, then the other's.
    const QLatin1String back("back"), start("start");
    const std::pair<int, std::pair<QLatin1String, QLatin1String>> own[] = { { kArcadeCoin, { back, start } },
                                                                            { kArcadeStart, { start, back } } };
    for (const auto &[index, tokens] : own) {
        if (index >= inputs.size() || shape.has(inputs.at(index)))
            continue;
        for (const QLatin1String &token : { tokens.first, tokens.second }) {
            const int other = int(inputs.indexOf(token));
            if (!shape.has(token) || other == kArcadeCoin || other == kArcadeStart)
                continue;
            if (other >= 0)
                inputs[other] = QString();
            inputs[index] = token;
            break;
        }
    }
    return inputs;
}

QString mameInput(const PadShape &shape, const QString &token) {
    if (!shape.has(token))
        return QString();
    const QString name = withoutSign(token);
    int number = 0;
    for (const char *numbered : kMameNumbered) {
        const QLatin1String button(numbered);
        const bool trigger = button.endsWith(QLatin1String("trigger"));
        if (!shape.inputs.contains(button) || (trigger && !shape.buttonTriggers.contains(button)))
            continue;
        ++number;
        if (name == button)
            return trigger && !token.endsWith(QLatin1Char('+')) ? QString() : QStringLiteral("BUTTON%1").arg(number);
    }
    if (token == QLatin1String("back"))
        return QStringLiteral("SELECT");
    if (token == QLatin1String("start"))
        return QStringLiteral("START");
    for (const Axis &a : kAxes) {
        if (token == QLatin1String(a.token))
            return QLatin1String(a.mame);
    }
    return QString();
}

QString retroarchBind(const QString &token) {
    for (const Button &b : kButtons) {
        if (token == QLatin1String(b.token))
            return QString::number(b.sdl);
    }
    for (const Axis &a : kAxes) {
        if (token == QLatin1String(a.token))
            return QLatin1String(a.bind);
    }
    return QString();
}

LabelStyle labelStyleFromName(const QString &name) {
    for (const Style &s : kStyles) {
        if (name.compare(QLatin1String(s.name), Qt::CaseInsensitive) == 0)
            return s.style;
    }
    for (const auto &old : kOldStyleNames) {
        if (name.compare(QLatin1String(old.name), Qt::CaseInsensitive) == 0)
            return old.style;
    }
    return LabelStyle::Auto;
}

QString labelStyleName(LabelStyle style) {
    return QLatin1String(kStyles[int(style)].name);
}

QString labelStyleTitle(LabelStyle style) {
    return QLatin1String(kStyles[int(style)].title);
}

QVariantList labelStyles() {
    QVariantList styles;
    for (const Style &s : kStyles)
        styles << QVariantMap{ { QStringLiteral("style"), QLatin1String(s.name) },
                               { QStringLiteral("title"), QLatin1String(s.title) } };
    return styles;
}

QString inputLabel(LabelStyle style, const QString &token) {
    static const QHash<QString, QString> dpad = {
        { QStringLiteral("dpup"),    QStringLiteral("D-PAD ▲") },
        { QStringLiteral("dpdown"),  QStringLiteral("D-PAD ▼") },
        { QStringLiteral("dpleft"),  QStringLiteral("D-PAD ◄") },
        { QStringLiteral("dpright"), QStringLiteral("D-PAD ►") },
    };
    if (dpad.contains(token))
        return dpad.value(token);

    // A stick's direction: leftx-, lefty+, rightx+... An arcade stick's
    // joystick comes as the left stick.
    const bool left = token.startsWith(QLatin1String("leftx")) || token.startsWith(QLatin1String("lefty"));
    const bool right = token.startsWith(QLatin1String("rightx")) || token.startsWith(QLatin1String("righty"));
    if ((left || right) && (token.endsWith('-') || token.endsWith('+'))) {
        const bool across = token.at(left ? 4 : 5) == QLatin1Char('x');
        const bool minus = token.endsWith('-');
        const QString arrow = across ? (minus ? QStringLiteral("◄") : QStringLiteral("►"))
                                     : (minus ? QStringLiteral("▲") : QStringLiteral("▼"));
        const QString stick = left ? (style == LabelStyle::Numbers ? QStringLiteral("JOYSTICK") : QStringLiteral("L STICK"))
                                   : QStringLiteral("R STICK");
        return stick + QLatin1Char(' ') + arrow;
    }

    for (const Names &n : kNames) {
        if (token != QLatin1String(n.token))
            continue;
        switch (style) {
        case LabelStyle::Shapes:  return QString::fromUtf8(n.shapes);
        case LabelStyle::ARight:  return QString::fromUtf8(n.aRight);
        case LabelStyle::Numbers: return QString::fromUtf8(n.numbers);
        case LabelStyle::Auto:
        case LabelStyle::ABelow:  return QString::fromUtf8(n.aBelow);
        }
    }
    // The paddles and anything else: as input.cfg names it.
    QString plain = token;
    if (plain.endsWith('+') || plain.endsWith('-'))
        plain.chop(1);
    return plain.toUpper();
}

namespace {

bool isHexGuid(const QString &guid) {
    if (guid.size() != 32)
        return false;
    return std::all_of(guid.cbegin(), guid.cend(), [](QChar c) {
        return std::isxdigit(static_cast<unsigned char>(c.toLatin1())) != 0;
    });
}

// SDL's GUID with a vendor and a product (SDL_CreateJoystickGUID()): its bus,
// its name's checksum, then the vendor and the product, two bytes each,
// little-endian, with two bytes of zeros after each; then the version and
// the driver's two bytes. A GUID SDL knows no vendor and product of has its
// name where they would be, which leaves no zeros there.
bool hasVendorAndProduct(const QString &guid) {
    return guid.mid(12, 4) == QLatin1String("0000") && guid.mid(20, 4) == QLatin1String("0000")
           && (guid.mid(8, 4) != QLatin1String("0000") || guid.mid(16, 4) != QLatin1String("0000"));
}

// The GUID's vendor in it ("5e04"), of a key or a GUID made stable.
QString guidVendor(const QString &guid) {
    return guid.mid(8, 4);
}

} // namespace

QString stablePadGuid(const QString &sdlGuid) {
    const QString guid = sdlGuid.toLower();
    if (!isHexGuid(guid))
        return guid;
    if (hasVendorAndProduct(guid))
        return QStringLiteral("00000000") + guid.mid(8, 4) + QStringLiteral("0000") + guid.mid(16, 4)
               + QStringLiteral("000000000000");
    // XInput's ('x', the driver's byte) without a vendor and a product: the
    // checksum of a name that is its slot's.
    if (guid.mid(28, 2) == QLatin1String("78")) {
        QString out = guid;
        out.replace(4, 4, QStringLiteral("0000"));
        return out;
    }
    return guid;
}

QString padKey(const QString &sdlGuid) {
    return kPadKeyPrefix + stablePadGuid(sdlGuid);
}

QString currentKey(const QString &key) {
    return isPadKey(key) ? padKey(key.mid(kPadKeyPrefix.size())) : key;
}

QString padModelName(const QString &name) {
    static const QRegularExpression slot(QStringLiteral("^((?:XInput|X360) .*\\S)\\s+#\\d+$"));
    const QRegularExpressionMatch match = slot.match(name);
    return match.hasMatch() ? match.captured(1) : name;
}

QString sharedPadKey(const QString &key, const QString &name, const QHash<QString, Profile> &profiles) {
    const QString guid = key.mid(kPadKeyPrefix.size());
    if (!isPadKey(key) || profiles.contains(key) || !isHexGuid(guid) || !hasVendorAndProduct(guid)
        || guidVendor(guid) == QLatin1String("0000"))
        return key;
    const QString model = padModelName(name);
    if (model.isEmpty())
        return key;
    // By key, so that the one taken is the same at every start.
    QStringList keys = profiles.keys();
    keys.sort();
    for (const QString &other : std::as_const(keys)) {
        const QString otherGuid = other.mid(kPadKeyPrefix.size());
        if (isPadKey(other) && isHexGuid(otherGuid) && hasVendorAndProduct(otherGuid)
            && guidVendor(otherGuid) == guidVendor(guid) && padModelName(profiles.value(other).name) == model)
            return other;
    }
    return key;
}

QString guidDevicePart(const QString &sdlGuid) {
    const QString guid = sdlGuid.trimmed().toLower();
    return isHexGuid(guid) && hasVendorAndProduct(guid) ? guid.mid(8, 20) : QString();
}

bool guidVendorProduct(const QString &sdlGuid, quint16 *vendor, quint16 *product) {
    const QString guid = sdlGuid.trimmed().toLower();
    if (!isHexGuid(guid) || !hasVendorAndProduct(guid))
        return false;
    // Two bytes each, little-endian.
    const auto number = [&guid](int at) { return quint16(guid.mid(at + 2, 2).toUInt(nullptr, 16) << 8 | guid.mid(at, 2).toUInt(nullptr, 16)); };
    *vendor = number(8);
    *product = number(16);
    return true;
}

bool sameModel(const QString &keyA, const QString &nameA, const QString &keyB, const QString &nameB) {
    const QString a = keyA.mid(kPadKeyPrefix.size());
    const QString b = keyB.mid(kPadKeyPrefix.size());
    if (!isPadKey(keyA) || !isPadKey(keyB) || !isHexGuid(a) || !isHexGuid(b) || !hasVendorAndProduct(a)
        || !hasVendorAndProduct(b) || guidVendor(a) == QLatin1String("0000") || guidVendor(a) != guidVendor(b))
        return false;
    const QString model = padModelName(nameA);
    return !model.isEmpty() && model == padModelName(nameB);
}

bool isPadKey(const QString &key) {
    return key.startsWith(kPadKeyPrefix);
}

bool isJammaStick(const QString &name) {
    return name.startsWith(QLatin1String("OSD/OS JAMMA"));
}

QString legacyJammaKey(const QString &sdlGuid, const QString &name) {
    if (sdlGuid.size() != 32)
        return QString();
    // SDL's GUID of a device with neither: its bus and CRC, then its name in
    // the twelve bytes left, a nul at its end.
    QByteArray named = name.toUtf8().left(11);
    named.append(QByteArray(12 - named.size(), '\0'));
    return padKey(sdlGuid.left(8) + QString::fromLatin1(named.toHex()));
}

QString evdevKey(int bus, int vendor, int product) {
    return QStringLiteral("kbd-%1-%2-%3")
        .arg(bus & 0xffff, 4, 16, QLatin1Char('0'))
        .arg(vendor & 0xffff, 4, 16, QLatin1Char('0'))
        .arg(product & 0xffff, 4, 16, QLatin1Char('0'));
}

bool looksLikeUsbAudioHid(const QString &name) {
    const QString n = name.trimmed().toLower();
    if (n.isEmpty())
        return false;
    if (n.contains(QLatin1String("usb audio"))
        || n.contains(QLatin1String("usb pnp sound"))
        || n.contains(QLatin1String("usb headphone"))
        || n.contains(QLatin1String("usb sound"))
        || n.contains(QLatin1String("usb headset")))
        return true;
    if (n.contains(QLatin1String("cm108")) || n.contains(QLatin1String("cm119"))
        || n.contains(QLatin1String("cm6206")) || n.contains(QLatin1String("pcm270"))
        || n.contains(QLatin1String("pcm290")))
        return true;
    if (n.contains(QLatin1String("c-media"))
        && (n.contains(QLatin1String("sound")) || n.contains(QLatin1String("audio"))
            || n.contains(QLatin1String("headphone"))))
        return true;
    // Generic product strings on cheap adapters (often without a "USB" prefix).
    if ((n.contains(QLatin1String("audio device")) || n.contains(QLatin1String("sound device"))
         || n.contains(QLatin1String("audio adapter")) || n.contains(QLatin1String("sound adapter")))
        && !n.contains(QLatin1String("controller")) && !n.contains(QLatin1String("gamepad")))
        return true;
    return false;
}

bool hasMouseButtons(const QSet<int> &keys) {
#ifdef Q_OS_LINUX
    for (const int k : keys) {
        if ((k >= BTN_JOYSTICK && k < BTN_DIGI) || (k >= BTN_TRIGGER_HAPPY && k <= BTN_TRIGGER_HAPPY40))
            return false;
    }
    return keys.contains(BTN_LEFT) || keys.contains(BTN_RIGHT);
#else
    Q_UNUSED(keys)
    return false;
#endif
}

NodeKind classifyNode(const QSet<int> &keys) {
#ifdef Q_OS_LINUX
    // A joystick's or a gamepad's buttons: SDL's to read.
    for (const int k : keys) {
        if ((k >= BTN_JOYSTICK && k < BTN_DIGI) || (k >= BTN_TRIGGER_HAPPY && k <= BTN_TRIGGER_HAPPY40))
            return NodeKind::None;
    }
    if (keys.contains(KEY_A) && keys.contains(KEY_Z) && keys.contains(KEY_ENTER))
        return NodeKind::Keyboard;
    // A USB sound card's Consumer Control HID: Mute / Volume, and often
    // Play/Pause / Next / Prev with no navigation keys. Not a remote to list
    // in Settings → Controls. A TV remote that also has arrows or Home still
    // counts as a remote below.
    {
        static const int kSoundHidKeys[] = {
            KEY_MUTE, KEY_VOLUMEUP, KEY_VOLUMEDOWN, KEY_MICMUTE,
            KEY_PLAYPAUSE, KEY_PLAY, KEY_PAUSE, KEY_STOP,
            KEY_NEXTSONG, KEY_PREVIOUSSONG, KEY_REWIND, KEY_FASTFORWARD,
        };
        bool any = false;
        bool only = !keys.isEmpty();
        for (const int k : keys) {
            bool sound = false;
            for (int v : kSoundHidKeys) {
                if (k == v) {
                    sound = true;
                    break;
                }
            }
            if (sound)
                any = true;
            else
                only = false;
        }
        if (any && only)
            return NodeKind::None;
    }
    // What a remote has, its own buttons (Consumer Control) or a few keys; a
    // mouse has only buttons, a power button only that.
    static const int kRemoteKeys[] = {
        KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_ENTER, KEY_OK, KEY_SELECT, KEY_ESC, KEY_BACK,
        KEY_HOMEPAGE, KEY_MENU, KEY_INFO, KEY_EXIT, KEY_PLAYPAUSE, KEY_PLAY, KEY_PAUSE, KEY_STOP,
        KEY_REWIND, KEY_FASTFORWARD, KEY_NEXTSONG, KEY_PREVIOUSSONG, KEY_VOLUMEUP, KEY_VOLUMEDOWN,
        KEY_MUTE, KEY_CHANNELUP, KEY_CHANNELDOWN, KEY_RED, KEY_GREEN, KEY_YELLOW, KEY_BLUE,
    };
    for (const int k : kRemoteKeys) {
        if (keys.contains(k))
            return NodeKind::Remote;
    }
#else
    Q_UNUSED(keys)
#endif
    return NodeKind::None;
}

Profile Profile::fromVariant(const QVariant &value) {
    Profile p;
    const QVariantMap map = value.toMap();
    p.name = map.value(QStringLiteral("name")).toString();
    p.kind = map.value(QStringLiteral("kind")).toString();
    p.sdlType = map.value(QStringLiteral("sdl_type")).toInt();
    p.labels = labelStyleFromName(map.value(QStringLiteral("labels")).toString());
    const QVariantMap bindings = map.value(QStringLiteral("bindings")).toMap();
    for (auto it = bindings.cbegin(); it != bindings.cend(); ++it) {
        const QString action = actionOf(it.value().toString().toLower());
        if (!it.key().isEmpty() && !action.isEmpty())
            p.bindings.insert(it.key().toLower(), action);
    }
    // Its Arcade Buttons: each input one only (the first that has it, of a
    // file edited by hand), and none the page couldn't have set: none at
    // all without a Coin and a Start.
    const QVariantMap arcade = map.value(QStringLiteral("arcade")).toMap();
    const QString layout = arcade.value(QStringLiteral("layout")).toString().toLower();
    const auto read = [](const QVariantMap &inputs) {
        QStringList list;
        for (int i = 0; i < kArcadeInputs; ++i) {
            const QString token = inputs.value(arcadeInputName(i)).toString().toLower();
            list << (isArcadeToken(token) && !list.contains(token) ? token : QString());
        }
        if (list.value(kArcadeCoin).isEmpty() || list.value(kArcadeStart).isEmpty())
            list.clear();
        return list;
    };
    // Auto and Engine's chosen have no inputs of their own.
    if (layout == QLatin1String("auto") || layout == QLatin1String("default")) {
        p.arcadeLayout = layout;
    } else if (arcadeLayouts().contains(layout)) {
        const QVariantMap inputs = arcade.value(QStringLiteral("inputs")).toMap();
        p.arcade = inputs.isEmpty() ? arcadeLayoutInputs(layout) : read(inputs);
        if (p.arcade.value(kArcadeCoin).isEmpty() || p.arcade.value(kArcadeStart).isEmpty())
            p.arcade.clear();
        else
            p.arcadeLayout = layout;
    }
    // Custom's inputs, kept beside another layout's; Custom's own are its.
    if (p.arcadeLayout == QLatin1String("custom"))
        p.arcadeCustom = p.arcade;
    else
        p.arcadeCustom = read(arcade.value(QStringLiteral("custom")).toMap());
    return p;
}

QVariantMap Profile::toVariant() const {
    QVariantMap bindingsMap;
    for (auto it = bindings.cbegin(); it != bindings.cend(); ++it)
        bindingsMap.insert(it.key(), it.value());
    QVariantMap map{ { QStringLiteral("name"), name },
                     { QStringLiteral("kind"), kind },
                     { QStringLiteral("labels"), labelStyleName(labels) },
                     { QStringLiteral("bindings"), bindingsMap } };
    if (sdlType != 0)
        map.insert(QStringLiteral("sdl_type"), sdlType);
    const auto written = [](const QStringList &tokens) {
        QVariantMap inputs;
        for (int i = 0; i < kArcadeInputs; ++i)
            inputs.insert(arcadeInputName(i), tokens.value(i));
        return inputs;
    };
    // None chosen isn't written, unless it has Custom's inputs to keep.
    const bool keeps = !arcadeCustom.isEmpty() && arcadeLayout != QLatin1String("custom");
    if (!arcadeLayout.isEmpty() || keeps) {
        QVariantMap arcadeMap;
        if (!arcadeLayout.isEmpty())
            arcadeMap.insert(QStringLiteral("layout"), arcadeLayout);
        if (!arcade.isEmpty())
            arcadeMap.insert(QStringLiteral("inputs"), written(arcade));
        if (keeps)
            arcadeMap.insert(QStringLiteral("custom"), written(arcadeCustom));
        map.insert(QStringLiteral("arcade"), arcadeMap);
    }
    return map;
}

QStringList actionNames() {
    QStringList names;
    for (const ActionInfo &info : kActions)
        names << QLatin1String(info.name);
    return names;
}

QString actionOf(const QString &name) {
    if (name == QLatin1String("none"))
        return name;
    for (const ActionInfo &info : kActions) {
        if (name == QLatin1String(info.name))
            return name;
    }
    for (const auto &alias : kActionAliases) {
        if (name == QLatin1String(alias[0]))
            return QLatin1String(alias[1]);
    }
    return QString();
}

QString actionLabel(const QString &action) {
    for (const ActionInfo &info : kActions) {
        if (action == QLatin1String(info.name))
            return QString::fromUtf8(info.label);
    }
    return action;
}

Action actionFromName(const QString &name, bool *ok) {
    const QString action = actionOf(name);
    if (ok)
        *ok = !action.isEmpty();
    for (const ActionInfo &info : kActions) {
        if (action == QLatin1String(info.name))
            return info.action;
    }
    return Action::None;
}

QString actionName(Action a) {
    const ActionInfo *info = infoOf(a);
    return info ? QString::fromLatin1(info->name) : QStringLiteral("none");
}

int actionKey(Action a) {
    const ActionInfo *info = infoOf(a);
    return info ? info->key : 0;
}

QString actionMpvKey(Action a) {
    const ActionInfo *info = infoOf(a);
    return info ? QString::fromLatin1(info->mpvKey) : QString();
}

QString actionKeyName(Action a) {
    const ActionInfo *info = infoOf(a);
    return info ? QString::fromLatin1(info->keyName) : QString();
}

void setPlayerEnvironment(const QList<QPair<QString, QString>> &variables) {
    playerVariables() = variables;
}

void setIgnoredPads(const QStringList &vendorProducts) {
    ignoredPadList() = vendorProducts;
}

QStringList ignoredPads() {
    return ignoredPadList();
}

void applyPlayersTo(QProcessEnvironment &env) {
    // None inherited: a player without a controller has none.
    for (int p = 1; p <= kPlayers; ++p) {
        for (const char *part : { "_NAME", "_GUID", "_DEVICE" })
            env.remove(QStringLiteral("OSDOS_PLAYER%1%2").arg(p).arg(QLatin1String(part)));
    }
    for (const auto &variable : std::as_const(playerVariables()))
        env.insert(variable.first, variable.second);
    // Steam names the real pads its virtual ones stand in for there itself,
    // for the programs it starts: kept, with the menus' own after them.
    const QString ignore = QStringLiteral("SDL_GAMECONTROLLER_IGNORE_DEVICES");
    QStringList pads = env.value(ignore).split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (QString &pad : pads)
        pad = pad.trimmed();
    for (const QString &pad : std::as_const(ignoredPadList())) {
        if (!pads.contains(pad, Qt::CaseInsensitive))
            pads << pad;
    }
    if (!pads.isEmpty())
        env.insert(ignore, pads.join(QLatin1Char(',')));
}

namespace {

// One variable of each player's, OSDOS_PLAYER<n><part>: "" for a player
// without a controller.
QStringList playerValues(const char *part) {
    QStringList values;
    for (int p = 1; p <= kPlayers; ++p) {
        const QString name = QStringLiteral("OSDOS_PLAYER%1").arg(p) + QLatin1String(part);
        QString value;
        for (const auto &variable : std::as_const(playerVariables())) {
            if (variable.first == name)
                value = variable.second;
        }
        values << value;
    }
    return values;
}

} // namespace

QStringList playerGuids() {
    return playerValues("_GUID");
}

QStringList playerNames() {
    return playerValues("_NAME");
}

namespace {

// MAME's keys for players 1 to 4: SDL's name, RetroArch's.
struct ArcadeKey {
    const char *sdl;
    const char *retroarch;
};
const ArcadeKey kArcadeKeys[kKeyPlayers][kKeyInputs] = {
    { { "Up", "up" }, { "Down", "down" }, { "Left", "left" }, { "Right", "right" },
      { "Left Ctrl", "ctrl" }, { "Left Alt", "alt" }, { "Space", "space" }, { "Left Shift", "shift" },
      { "Z", "z" }, { "X", "x" }, { "C", "c" }, { "V", "v" }, { "5", "num5" }, { "1", "num1" } },
    { { "R", "r" }, { "F", "f" }, { "D", "d" }, { "G", "g" },
      { "A", "a" }, { "S", "s" }, { "Q", "q" }, { "W", "w" }, { "E", "e" }, { "", "" }, { "", "" }, { "", "" },
      { "6", "num6" }, { "2", "num2" } },
    { { "I", "i" }, { "K", "k" }, { "J", "j" }, { "L", "l" },
      { "Right Ctrl", "rctrl" }, { "Right Shift", "rshift" }, { "Return", "enter" }, { "", "" }, { "", "" },
      { "", "" }, { "", "" }, { "", "" }, { "7", "num7" }, { "3", "num3" } },
    { { "Keypad 8", "keypad8" }, { "Keypad 2", "keypad2" }, { "Keypad 4", "keypad4" }, { "Keypad 6", "keypad6" },
      { "Keypad 0", "keypad0" }, { "Keypad .", "kp_period" }, { "Keypad Enter", "kp_enter" }, { "", "" },
      { "", "" }, { "", "" }, { "", "" }, { "", "" }, { "8", "num8" }, { "4", "num4" } },
};

QStringList arcadeKeys(int player, bool sdl) {
    QStringList keys;
    if (player < 1 || player > kKeyPlayers)
        return keys;
    for (const ArcadeKey &key : kArcadeKeys[player - 1])
        keys << QLatin1String(sdl ? key.sdl : key.retroarch);
    return keys;
}

} // namespace

QStringList arcadeKeysSdl(int player) {
    return arcadeKeys(player, true);
}

QStringList arcadeKeysRetroArch(int player) {
    return arcadeKeys(player, false);
}

QString joystickDeviceOrder(const QStringList &devices) {
    QStringList nodes;
    for (const QString &device : devices) {
        // Not one with ':' in it, which SDL would read as two.
        if (device.startsWith(QLatin1String("/dev/input/event")) && !device.contains(QLatin1Char(':'))
            && !nodes.contains(device))
            nodes << device;
    }
    return nodes.join(QLatin1Char(':'));
}

QString playerJoystickDevices() {
    return joystickDeviceOrder(playerValues("_DEVICE"));
}

bool nodeBefore(const QString &a, const QString &b) {
    // The path without the number at its end, and that number (-1 for none).
    const auto split = [](const QString &path) {
        int digits = int(path.size());
        while (digits > 0 && path.at(digits - 1).isDigit())
            --digits;
        bool ok = false;
        const qlonglong number = path.mid(digits).toLongLong(&ok);
        return std::make_pair(path.left(digits), ok ? number : -1);
    };
    const auto [stemA, numberA] = split(a);
    const auto [stemB, numberB] = split(b);
    if (stemA != stemB)
        return a < b;
    if (numberA != numberB)
        return numberA < numberB;
    return a < b;
}

void setPlayerArcade(const QList<ArcadeBinds> &players) {
    playerArcadeBinds() = players;
}

QList<ArcadeBinds> playerArcade() {
    QList<ArcadeBinds> binds = playerArcadeBinds();
    binds.resize(kPlayers);
    return binds;
}

static bool &sdlOnSdl3() {
    static bool onSdl3 = false;
    return onSdl3;
}

void setSdl2OnSdl3(bool onSdl3) {
    sdlOnSdl3() = onSdl3;
}

bool sdl2OnSdl3() {
    return sdlOnSdl3();
}

QString playersLogLine(const QString &engine, const QString &driver, bool manyButtons,
                       const QList<QStringList> &applied, const QStringList &devices) {
    const QStringList names = playerNames();
    const QStringList guids = playerGuids();
    const QList<ArcadeBinds> arcade = playerArcade();
    QStringList players;
    for (int p = 0; p < kPlayers; ++p) {
        if (guids.value(p).isEmpty())
            continue;
        const ArcadeBinds &binds = arcade.at(p);
        const QString layout = binds.layout.isEmpty() ? QStringLiteral("default") : binds.layout;
        QString title = arcadeLayoutTitle(layout);
        if (layout == QLatin1String("auto"))
            title += QStringLiteral(" (%1)").arg(arcadeLayoutTitle(manyButtons ? QStringLiteral("fighting6")
                                                                               : QStringLiteral("neogeo4")));
        const QStringList written = applied.value(p);
        QStringList shown;
        for (const QString &bind : written)
            shown << (bind.isEmpty() ? QStringLiteral("-") : bind);
        // The whole GUID beside the key, which leaves out what changes from
        // one connection to the next: it is what an engine is told the
        // player's pad is by (MAME's mapdevice lines, a recomp engine's
        // [controllers]), and what its SDL must find the pad as for the
        // player to get it.
        QString line = QStringLiteral("P%1 \"%2\" %3, SDL GUID %4, layout %5, ")
                           .arg(p + 1)
                           .arg(names.value(p), binds.key.isEmpty() ? padKey(guids.value(p)) : binds.key,
                                guids.value(p), title);
        line += written.isEmpty() ? (layout == QLatin1String("default") ? QStringLiteral("the engine's own buttons")
                                                                        : QStringLiteral("not applied (online)"))
                                  : QStringLiteral("buttons 1-8, coin, start: ") + shown.join(QLatin1Char(' '));
        if (!devices.value(p).isEmpty())
            line += QStringLiteral(", device \"%1\"").arg(devices.value(p));
        players << line;
    }
    return QStringLiteral("game starts in %1, joypad driver %2: %3")
        .arg(engine, driver, players.isEmpty() ? QStringLiteral("no player has a pad") : players.join(QStringLiteral("; ")));
}

void setPadMappings(const QStringList &mappings) {
    padMappingsKept() = mappings;
}

QStringList padMappings() {
    return padMappingsKept();
}

QString mappingWithoutCrc(const QString &mapping) {
    // "0300a1b25e040000e002000003090000,Xbox 360 Controller,a:b0,...": the
    // GUID's 32 hex digits, then the name; the CRC is the fifth to eighth.
    if (mapping.size() < 33 || mapping.at(32) != QLatin1Char(','))
        return mapping;
    for (int i = 0; i < 32; ++i) {
        // As an unsigned char: a Latin-1 letter above 0x7f is negative as
        // a char, which isxdigit() doesn't take.
        if (!std::isxdigit(static_cast<unsigned char>(mapping.at(i).toLatin1())))
            return mapping;
    }
    QString out = mapping;
    out.replace(4, 4, QStringLiteral("0000"));
    return out;
}

void KeySources::pressed(const QString &device, int code, qint64 ms) {
    while (!m_pending.isEmpty()
           && (ms - m_pending.first().ms > kPressWindowMs || m_pending.size() >= kMaxPending))
        m_pending.removeFirst();
    m_pending.append({ device, code, ms });
}

QString KeySources::takePress(quint32 nativeScanCode, qint64 ms) {
    // libinput and X11 report the evdev code plus 8. The latest press of it is
    // this one: an older one may be a press Qt never had (its window wasn't
    // the active one), which a newer press of the key elsewhere must not take.
    const int codes[] = { int(nativeScanCode) - 8, int(nativeScanCode) };
    for (const int code : codes) {
        for (int i = m_pending.size() - 1; i >= 0; --i) {
            const Press &p = m_pending.at(i);
            if (p.code != code || ms - p.ms > kPressWindowMs)
                continue;
            const QString device = p.device;
            m_pending.removeAt(i);
            m_held.insert(code, device);
            return device;
        }
    }
    return QString();
}

QString KeySources::heldBy(quint32 nativeScanCode) const {
    const QString device = m_held.value(int(nativeScanCode) - 8);
    return device.isEmpty() ? m_held.value(int(nativeScanCode)) : device;
}

void KeySources::released(quint32 nativeScanCode) {
    if (!m_held.remove(int(nativeScanCode) - 8))
        m_held.remove(int(nativeScanCode));
}

void KeySources::forget(const QString &device) {
    m_pending.erase(std::remove_if(m_pending.begin(), m_pending.end(),
                                   [&](const Press &p) { return p.device == device; }),
                    m_pending.end());
    for (auto it = m_held.begin(); it != m_held.end();) {
        if (it.value() == device)
            it = m_held.erase(it);
        else
            ++it;
    }
}

} // namespace controllers
