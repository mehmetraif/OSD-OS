#include "PadHold.h"
#include <QDir>
#include <QFile>
#include <QSocketNotifier>
#include <QTimer>
#include <algorithm>
#include <utility>
#ifdef Q_OS_LINUX
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

PadHold::PadHold(QObject *parent) : QObject(parent), m_timer(new QTimer(this)) {
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, [this] {
        if (!m_watching || m_fired)
            return;
        m_fired = true;
        emit held();
    });
}

PadHold::~PadHold() {
    stop();
}

bool PadHold::available() {
#ifdef Q_OS_LINUX
    return true;
#else
    return false;
#endif
}

QString PadHold::guidOf(quint16 bus, quint16 vendor, quint16 product, quint16 version) {
    // Little-endian 16-bit words: bus, CRC (0), vendor, 0, product, 0,
    // version, 0, as SDL's GUID of a Linux evdev pad.
    const auto le = [](quint16 v) {
        return QStringLiteral("%1%2").arg(v & 0xFF, 2, 16, QLatin1Char('0')).arg(v >> 8, 2, 16, QLatin1Char('0'));
    };
    return le(bus) + QStringLiteral("0000") + le(vendor) + QStringLiteral("0000") + le(product)
           + QStringLiteral("0000") + le(version) + QStringLiteral("0000");
}

std::pair<int, int> PadHold::exitKeys(const QList<int> &keys, const QString &guid, const QStringList &mappings) {
#ifdef Q_OS_LINUX
    constexpr int kJoystick = BTN_JOYSTICK;
    constexpr int kSelect = BTN_SELECT;
    constexpr int kStart = BTN_START;
#else
    constexpr int kJoystick = 0x120;
    constexpr int kSelect = 0x13a;
    constexpr int kStart = 0x13b;
#endif
    // SDL's numbering of the node's buttons: its keys from BTN_JOYSTICK on,
    // then those below it, each in order.
    QList<int> sorted = keys;
    std::sort(sorted.begin(), sorted.end());
    QList<int> numbered;
    for (int code : std::as_const(sorted)) {
        if (code >= kJoystick)
            numbered << code;
    }
    for (int code : std::as_const(sorted)) {
        if (code < kJoystick)
            numbered << code;
    }
    // Its mapping by its GUID, the CRC's field and, for a second look, the
    // version's left aside.
    const auto same = [](const QString &a, const QString &b, bool version) {
        if (a.size() != 32 || b.size() != 32)
            return false;
        for (int i = 0; i < 32; ++i) {
            if ((i >= 4 && i < 8) || (!version && i >= 24 && i < 28))
                continue;
            if (a.at(i).toLower() != b.at(i).toLower())
                return false;
        }
        return true;
    };
    for (const bool version : { true, false }) {
        for (const QString &line : mappings) {
            const QStringList fields = line.split(QLatin1Char(','));
            if (fields.size() < 3 || !same(fields.first(), guid, version))
                continue;
            int back = -1, start = -1;
            for (const QString &field : fields) {
                const QString key = field.section(QLatin1Char(':'), 0, 0);
                const QString input = field.section(QLatin1Char(':'), 1);
                if (!input.startsWith(QLatin1Char('b')))
                    continue;
                bool ok = false;
                const int n = input.mid(1).toInt(&ok);
                if (!ok || n < 0 || n >= numbered.size())
                    continue;
                if (key == QLatin1String("back"))
                    back = numbered.at(n);
                else if (key == QLatin1String("start"))
                    start = numbered.at(n);
            }
            if (back >= 0 && start >= 0)
                return { back, start };
        }
    }
    if (keys.contains(kSelect) && keys.contains(kStart))
        return { kSelect, kStart };
    return { -1, -1 };
}

void PadHold::addNode(int fd, bool own, int back, int start) {
    Node *node = new Node;
    node->fd = fd;
    node->own = own;
    node->back = back;
    node->start = start;
    node->notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(node->notifier, &QSocketNotifier::activated, this, [this, node] { read(node); });
    m_nodes.append(node);
}

void PadHold::adoptForTest(int fd, int backCode, int startCode) {
#ifdef Q_OS_LINUX
    // Read as a node is, what is there and no more.
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
#endif
    addNode(fd, false, backCode, startCode);
}

void PadHold::start(const QStringList &mappings) {
    stop();
    m_watching = true;
    m_fired = false;
#ifdef Q_OS_LINUX
    const QDir dir(QStringLiteral("/dev/input"));
    const QStringList entries = dir.entryList({ QStringLiteral("event*") }, QDir::System);
    for (const QString &entry : entries) {
        const int fd = ::open(QFile::encodeName(dir.filePath(entry)).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        constexpr int kBitsPerLong = 8 * sizeof(unsigned long);
        unsigned long bits[(KEY_MAX + kBitsPerLong) / kBitsPerLong] = {};
        struct input_id id = {};
        if (::ioctl(fd, EVIOCGID, &id) < 0 || ::ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(bits)), bits) < 0) {
            ::close(fd);
            continue;
        }
        QList<int> keys;
        bool pad = false;
        for (int k = 0; k <= KEY_MAX; ++k) {
            if ((bits[k / kBitsPerLong] >> (k % kBitsPerLong)) & 1UL) {
                keys << k;
                // A joystick's or a gamepad's buttons.
                pad = pad || (k >= BTN_JOYSTICK && k < BTN_DIGI);
            }
        }
        const auto [back, start] = pad ? exitKeys(keys, guidOf(id.bustype, id.vendor, id.product, id.version), mappings)
                                       : std::pair<int, int>{ -1, -1 };
        if (back < 0 || start < 0) {
            ::close(fd);
            continue;
        }
        addNode(fd, true, back, start);
    }
    if (!m_nodes.isEmpty())
        qInfo("[Arcade] Recomp engine: Coin and Start held %d s on any of %d pads ends the game",
              m_holdMs / 1000, int(m_nodes.size()));
#else
    Q_UNUSED(mappings)
#endif
}

void PadHold::stop() {
    m_watching = false;
    m_timer->stop();
    for (Node *node : std::as_const(m_nodes)) {
        delete node->notifier;
#ifdef Q_OS_LINUX
        if (node->own)
            ::close(node->fd);
#endif
        delete node;
    }
    m_nodes.clear();
}

void PadHold::read(Node *node) {
#ifdef Q_OS_LINUX
    struct input_event ev;
    for (;;) {
        const ssize_t n = ::read(node->fd, &ev, sizeof ev);
        if (n != ssize_t(sizeof ev)) {
            if (n < 0 && errno == EINTR)
                continue;
            // Gone (unplugged, the test's pipe closed): no longer read.
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK))
                node->notifier->setEnabled(false);
            break;
        }
        if (ev.type != EV_KEY)
            continue;
        if (ev.code == node->back)
            node->backDown = ev.value != 0;
        else if (ev.code == node->start)
            node->startDown = ev.value != 0;
    }
    update();
#else
    Q_UNUSED(node)
#endif
}

void PadHold::update() {
    const bool both = std::any_of(m_nodes.cbegin(), m_nodes.cend(),
                                  [](const Node *n) { return n->backDown && n->startDown; });
    if (!both)
        m_timer->stop();
    else if (!m_timer->isActive() && m_watching && !m_fired)
        m_timer->start(m_holdMs);
}
