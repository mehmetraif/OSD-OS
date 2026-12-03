#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <utility>

class QSocketNotifier;
class QTimer;

// The way back from a recomp engine's game (CPS-2 Recomp's, SF3comp's,
// Spelunkomp's): Coin and Start held together on a pad for two seconds
// (kHoldMs). Its program opens its own menu on a tap of the two (its
// training mode, every option, and Quit: their toolkit's, recomp-common's,
// alike), so OSD/OS's way out
// of a MAME or RetroArch game, the two pressed together at once, would never
// reach it there; held, the game is ended from here (ArcadeBackend sends its
// program SIGTERM, which its SDL turns into a quit, and it closes as from
// its menu's Quit, saving what it saves).
//
// While such a game runs (start() to stop()), every pad's event node in
// /dev/input is read beside the game, which has the pads through its own
// SDL: read, never grabbed (SDL 3's joystick code doesn't grab them either),
// so both see every press. A pad's Coin and Start are its Back and Start as
// OSD/OS's SDL maps it (the mapping InputManager hands the games,
// controllers::padMappings(), matched to the node by its GUID: bus, vendor,
// product and version), else the kernel's BTN_SELECT and BTN_START where
// the node has them; a node with neither isn't a pad's, and isn't read.
// held() comes once a start, as the two have been held together on one pad
// for kHoldMs; a tap (either let go sooner) does nothing here, the game's
// menu opening by itself. Linux only, where the nodes can be read (the
// input group's, which the image's user is in): elsewhere, and with no pad
// there, nothing is read and nothing is said, and the game's menu's Quit is
// the way back.
class PadHold : public QObject {
    Q_OBJECT
public:
    static constexpr int kHoldMs = 2000;

    explicit PadHold(QObject *parent = nullptr);
    ~PadHold() override;

    // Whether the hold can be watched on this system at all: Linux.
    static bool available();

    // The pads' nodes read, a hold of their Coin and Start watched for;
    // mappings: SDL's mapping lines of the pads OSD/OS knows. Started again,
    // the nodes are found anew.
    void start(const QStringList &mappings);
    void stop();
    bool watching() const { return m_watching; }
    // How many pads are read (the log says it once a start).
    int padCount() const { return int(m_nodes.size()); }

    // A test's stand-in pad: a pipe of struct input_event, its Coin and
    // Start the given key codes; read while the watch is on.
    void adoptForTest(int fd, int backCode, int startCode);
    void setHoldMs(int ms) { m_holdMs = ms; }

    // The key codes of a node's Back and Start (its kernel's names for its
    // keys, EV_KEY codes): by the SDL mapping of its GUID among mappings,
    // where one has them as buttons (bN, SDL's numbering of the node's
    // keys: BTN_JOYSTICK on, then those below), else BTN_SELECT and
    // BTN_START where it has them; -1 for none. keys: the node's EV_KEY
    // codes. guid: SDL's GUID of the node, as guidOf() makes it.
    static std::pair<int, int> exitKeys(const QList<int> &keys, const QString &guid, const QStringList &mappings);
    // SDL's GUID of an evdev node (its bus, vendor, product and version,
    // the CRC of its name left as 0, as padMappings() writes it).
    static QString guidOf(quint16 bus, quint16 vendor, quint16 product, quint16 version);

signals:
    void held();

private:
    struct Node {
        int fd = -1;
        bool own = true;   // opened here, closed here
        int back = -1;
        int start = -1;
        bool backDown = false;
        bool startDown = false;
        QSocketNotifier *notifier = nullptr;
    };
    void addNode(int fd, bool own, int back, int start);
    void read(Node *node);
    void update();

    QList<Node *> m_nodes;
    QTimer *m_timer = nullptr;
    int m_holdMs = kHoldMs;
    bool m_watching = false;
    bool m_fired = false;
};
