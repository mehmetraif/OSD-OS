#include "PadHold.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QSocketNotifier>
#include <QTimer>
#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>
#ifdef Q_OS_LINUX
#include <cerrno>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace {
// How often, and how many times after a change, the pads' nodes are looked
// for again.
constexpr int kRescanMs = 500;
constexpr int kRescans = 10;
} // namespace

PadHold::PadHold(QObject *parent)
    : QObject(parent), m_rescan(new QTimer(this)), m_folder(QStringLiteral("/dev/input")) {
    m_rescan->setInterval(kRescanMs);
    connect(m_rescan, &QTimer::timeout, this, [this] {
        scan();
        // (for as long as the folder is away: the kernel takes it with the
        // last device)
        if (QFileInfo::exists(m_folder) && --m_rescansLeft <= 0)
            m_rescan->stop();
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
            // (a Back the mapping leaves out, by the kernel's name for it)
            if (back < 0 && start >= 0 && start != kSelect && keys.contains(kSelect))
                back = kSelect;
            if (start >= 0)
                return { back, start };
        }
    }
    if (keys.contains(kStart))
        return { keys.contains(kSelect) ? kSelect : -1, kStart };
    return { -1, -1 };
}

void PadHold::addNode(const QString &path, int fd, bool own, int back, int start) {
    Node *node = new Node;
    node->path = path;
    node->fd = fd;
    node->own = own;
    node->back = back;
    node->start = start;
    node->notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(node->notifier, &QSocketNotifier::activated, this, [this, node] { read(node); });
    node->timer = new QTimer(this);
    node->timer->setSingleShot(true);
    connect(node->timer, &QTimer::timeout, this, [this] {
        if (!m_watching || m_fired)
            return;
        m_fired = true;
        emit held();
    });
    m_nodes.append(node);
}

void PadHold::adoptForTest(int fd, int backCode, int startCode) {
#ifdef Q_OS_LINUX
    // Read as a node is, what is there and no more.
    ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
#endif
    addNode(QString(), fd, false, backCode, startCode);
}

void PadHold::setFolderForTest(const QString &folder, int backCode, int startCode) {
    m_folder = folder;
    m_testKeys = { backCode, startCode };
}

int PadHold::holdMs(const Node *node) const {
    if (m_testMs > 0)
        return m_testMs;
    return m_hung ? kHungMs : node->back < 0 ? kAloneMs : kHoldMs;
}

void PadHold::start(const QStringList &mappings, bool hung) {
    stop();
    m_watching = true;
    m_fired = false;
    m_hung = hung;
    m_mappings = mappings;
#ifdef Q_OS_LINUX
    scan();
    m_watcher = new QFileSystemWatcher(this);
    m_watcher->addPath(m_folder);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        m_rescansLeft = kRescans;
        m_rescan->start();
    });
    if (!m_nodes.isEmpty())
        qInfo("[Arcade] Coin and Start held %d s on any of %d pads ends the game%s",
              (m_hung ? kHungMs : kHoldMs) / 1000, int(m_nodes.size()), m_hung ? " where it no longer answers" : "");
#endif
}

void PadHold::scan() {
#ifdef Q_OS_LINUX
    if (!m_watching)
        return;
    const QDir dir(m_folder);
    // (the folder made anew is watched anew)
    if (m_watcher && dir.exists() && m_watcher->directories().isEmpty())
        m_watcher->addPath(m_folder);
    const QStringList entries = dir.entryList({ QStringLiteral("event*") }, QDir::System);
    for (const QString &entry : entries) {
        const QString path = dir.filePath(entry);
        if (std::any_of(m_nodes.cbegin(), m_nodes.cend(), [&path](const Node *n) { return n->path == path; }))
            continue;
        const int fd = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        auto [back, start] = m_testKeys;
        if (start < 0) {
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
            if (pad)
                std::tie(back, start) = exitKeys(keys, guidOf(id.bustype, id.vendor, id.product, id.version), m_mappings);
        }
        if (start < 0 || (back < 0 && m_hung)) {
            ::close(fd);
            continue;
        }
        addNode(path, fd, true, back, start);
    }
#endif
}

void PadHold::stop() {
    m_watching = false;
    m_rescan->stop();
    delete std::exchange(m_watcher, nullptr);
    while (!m_nodes.isEmpty())
        drop(m_nodes.last());
}

void PadHold::drop(Node *node) {
    m_nodes.removeOne(node);
    // (its own slot may be the one running)
    node->notifier->setEnabled(false);
    node->notifier->deleteLater();
    node->timer->stop();
    node->timer->deleteLater();
#ifdef Q_OS_LINUX
    if (node->own)
        ::close(node->fd);
#endif
    delete node;
}

void PadHold::readState(Node *node) {
#ifdef Q_OS_LINUX
    constexpr int kBitsPerLong = 8 * sizeof(unsigned long);
    unsigned long bits[(KEY_MAX + kBitsPerLong) / kBitsPerLong] = {};
    if (::ioctl(node->fd, EVIOCGKEY(sizeof(bits)), bits) < 0)
        std::fill(std::begin(bits), std::end(bits), 0UL);
    const auto down = [&bits](int code) {
        return code >= 0 && ((bits[code / kBitsPerLong] >> (code % kBitsPerLong)) & 1UL);
    };
    node->backDown = down(node->back);
    node->startDown = down(node->start);
#else
    Q_UNUSED(node)
#endif
}

void PadHold::read(Node *node) {
#ifdef Q_OS_LINUX
    struct input_event ev;
    for (;;) {
        const ssize_t n = ::read(node->fd, &ev, sizeof ev);
        if (n != ssize_t(sizeof ev)) {
            if (n < 0 && errno == EINTR)
                continue;
            // Gone (unplugged, asleep, the test's pipe closed): no longer
            // read, and found again as it comes back.
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                drop(node);
                return;
            }
            break;
        }
        // The kernel's queue ran over: what came up to the next report is of
        // no use, and what is held is asked anew.
        if (ev.type == EV_SYN && ev.code == SYN_DROPPED) {
            node->dropped = true;
        } else if (node->dropped) {
            if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                node->dropped = false;
                readState(node);
            }
        } else if (ev.type == EV_KEY && ev.code == node->back) {
            node->backDown = ev.value != 0;
        } else if (ev.type == EV_KEY && ev.code == node->start) {
            node->startDown = ev.value != 0;
        }
    }
    update(node);
#else
    Q_UNUSED(node)
#endif
}

void PadHold::update(Node *node) {
    if (!node->startDown || (node->back >= 0 && !node->backDown))
        node->timer->stop();
    else if (!node->timer->isActive() && m_watching && !m_fired)
        node->timer->start(holdMs(node));
}
