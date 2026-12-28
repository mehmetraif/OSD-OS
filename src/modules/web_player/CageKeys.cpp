#include "CageKeys.h"
#include <QDebug>
#include <QFile>
#include <QHash>
#include <QSocketNotifier>
#include <QTemporaryFile>
#include <QTimer>
#include <cerrno>
#include <cstring>
#include <utility>
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
#define OSDOS_HAS_CAGE 1
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace {

// How long after the keyboard is made its first key is typed.
constexpr int kNoticedMs = 300;

// Linux's codes for the keys (linux/input-event-codes.h, which the BSDs
// don't have), as the protocol takes them.
[[maybe_unused]] quint32 codeOf(const QString &action) {
    static const QHash<QString, quint32> codes{
        { QStringLiteral("up"), 103 },   { QStringLiteral("down"), 108 },
        { QStringLiteral("left"), 105 }, { QStringLiteral("right"), 106 },
        { QStringLiteral("select"), 28 },       // KEY_ENTER
        { QStringLiteral("back"), 158 },        // KEY_BACK
        { QStringLiteral("play_pause"), 57 },   // KEY_SPACE
    };
    return codes.value(action);
}

#ifdef OSDOS_HAS_CAGE

// The client's objects, numbered in the order they are made, as the protocol
// has it. 1 is the display, there from the start.
enum Object : quint32 { Display = 1, Registry, Synced, Seat, Manager, Keyboard };

// The layout the keys above are read by: any, as none of them is a letter.
// Compiled by cage, with the files its own layout comes from.
constexpr char kKeymap[] =
    "xkb_keymap {\n"
    "xkb_keycodes { include \"evdev+aliases(qwerty)\" };\n"
    "xkb_types { include \"complete\" };\n"
    "xkb_compat { include \"complete\" };\n"
    "xkb_symbols { include \"pc+us+inet(evdev)\" };\n"
    "};\n";

// Numbers are in the machine's own order, and each argument fills 4 bytes.
void put(QByteArray &to, quint32 number) {
    to.append(reinterpret_cast<const char *>(&number), sizeof(number));
}
void put(QByteArray &to, const QByteArray &text) {
    put(to, quint32(text.size() + 1));
    to.append(text);
    to.append(4 - text.size() % 4, '\0');
}
quint32 numberAt(const QByteArray &from, qsizetype at) {
    quint32 number = 0;
    if (at + qsizetype(sizeof(number)) <= from.size())
        std::memcpy(&number, from.constData() + at, sizeof(number));
    return number;
}

#endif

} // namespace

CageKeys::CageKeys(const QString &whereFile, QObject *parent)
    : QObject(parent), m_whereFile(whereFile) {
    m_clock.start();
    m_noticed = new QTimer(this);
    m_noticed->setSingleShot(true);
    m_noticed->setInterval(kNoticedMs);
    connect(m_noticed, &QTimer::timeout, this, [this] {
        m_ready = m_fd >= 0;
        const QList<quint32> waiting = std::exchange(m_waiting, {});
        for (const quint32 code : waiting)
            sendKey(code);
    });
}

CageKeys::~CageKeys() {
    close();
}

#ifdef OSDOS_HAS_CAGE

bool CageKeys::attach() {
    return m_refused || m_fd >= 0 || open();
}

bool CageKeys::type(const QString &action) {
    const quint32 code = codeOf(action);
    if (!code || m_refused || !attach())
        return false;
    if (m_ready)
        sendKey(code);
    else
        m_waiting << code;
    return m_fd >= 0;
}

void CageKeys::close() {
    hangUp();
    m_refused = false;
}

void CageKeys::hangUp() {
    if (m_notifier) {
        // Later: this may be its own signal's doing.
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_fd >= 0)
        ::close(m_fd);
    m_fd = -1;
    m_in.clear();
    m_seat = m_manager = 0;
    m_ready = false;
    m_noticed->stop();
    m_waiting.clear();
}

bool CageKeys::open() {
    QFile where(m_whereFile);
    if (!where.open(QIODevice::ReadOnly))
        return false;
    const QByteArray folder = where.readLine().trimmed();
    const QByteArray name = where.readLine().trimmed();
    if (folder.isEmpty() || name.isEmpty())
        return false;
    const QByteArray path = name.startsWith('/') ? name : folder + '/' + name;

    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.size() >= qsizetype(sizeof(address.sun_path)))
        return false;
    std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
    m_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (m_fd < 0)
        return false;
    if (::connect(m_fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) != 0) {
        hangUp();
        return false;
    }
    m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &CageKeys::onReadable);

    // What cage has, then word that that was all of it.
    QByteArray registry, synced;
    put(registry, quint32(Registry));
    put(synced, quint32(Synced));
    send(Display, 1, registry);     // get_registry
    send(Display, 0, synced);       // sync
    return m_fd >= 0;
}

void CageKeys::onReadable() {
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::recv(m_fd, buffer, sizeof(buffer), MSG_DONTWAIT);
        if (n > 0) {
            m_in.append(buffer, n);
            continue;
        }
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            break;
        hangUp();    // cage has gone
        return;
    }
    // Each message: its object, its length and its number, then what it says.
    while (m_fd >= 0 && m_in.size() >= 8) {
        const quint32 header = numberAt(m_in, 4);
        const qsizetype length = header >> 16;
        if (length < 8) {
            hangUp();
            return;
        }
        if (m_in.size() < length)
            return;
        const quint32 object = numberAt(m_in, 0);
        const QByteArray body = m_in.mid(8, length - 8);
        m_in.remove(0, length);
        onEvent(object, quint16(header & 0xffff), body);
    }
}

void CageKeys::onEvent(quint32 object, quint16 opcode, const QByteArray &body) {
    if (object == Display && opcode == 0) {     // error: object, code, words
        qWarning("[WebPlayer] cage takes no keys from here: %s", body.mid(12).constData());
        hangUp();
    } else if (object == Registry && opcode == 0) {     // global: name, interface, version
        const quint32 length = numberAt(body, 4);
        const QByteArray interface = body.mid(8, qMax(1u, length) - 1);
        if (interface == "wl_seat" && !m_seat)
            m_seat = numberAt(body, 0);
        else if (interface == "zwp_virtual_keyboard_manager_v1")
            m_manager = numberAt(body, 0);
    } else if (object == Synced) {
        makeKeyboard();
    }
}

void CageKeys::makeKeyboard() {
    if (!m_seat || !m_manager) {
        // An old cage: said once a run, and no more is asked of it.
        qWarning("[WebPlayer] This cage takes no virtual keyboard (0.1.5 is the first that does)");
        hangUp();
        m_refused = true;
        return;
    }
    const auto bind = [this](quint32 name, const QByteArray &interface, quint32 as) {
        QByteArray body;
        put(body, name);
        put(body, interface);
        put(body, quint32(1));      // the version
        put(body, as);
        send(Registry, 0, body);
    };
    bind(m_seat, "wl_seat", Seat);
    bind(m_manager, "zwp_virtual_keyboard_manager_v1", Manager);
    QByteArray made;
    put(made, quint32(Seat));
    put(made, quint32(Keyboard));
    send(Manager, 0, made);         // create_virtual_keyboard

    QTemporaryFile keymap;
    if (!keymap.open() || keymap.write(kKeymap, sizeof(kKeymap)) != qint64(sizeof(kKeymap)) || !keymap.flush()) {
        qWarning("[WebPlayer] No keymap for cage: %s", qPrintable(keymap.errorString()));
        hangUp();
        return;
    }
    QByteArray map;
    put(map, quint32(1));           // xkb's text
    put(map, quint32(sizeof(kKeymap)));
    send(Keyboard, 0, map, keymap.handle());
    QByteArray none;
    for (int i = 0; i < 4; ++i)
        put(none, quint32(0));
    send(Keyboard, 2, none);        // modifiers
    m_noticed->start();
}

void CageKeys::sendKey(quint32 code) {
    for (const quint32 state : { 1u, 0u }) {
        QByteArray key;
        put(key, quint32(m_clock.elapsed()));
        put(key, code);
        put(key, state);
        send(Keyboard, 1, key);
    }
}

void CageKeys::send(quint32 object, quint16 opcode, const QByteArray &body, int fd) {
    if (m_fd < 0)
        return;
    QByteArray message;
    put(message, object);
    put(message, quint32(quint32(body.size() + 8) << 16 | opcode));
    message.append(body);

    iovec part{ message.data(), size_t(message.size()) };
    msghdr whole{};
    whole.msg_iov = &part;
    whole.msg_iovlen = 1;
    alignas(cmsghdr) char beside[CMSG_SPACE(sizeof(int))] = {};
    if (fd >= 0) {
        whole.msg_control = beside;
        whole.msg_controllen = sizeof(beside);
        cmsghdr *header = CMSG_FIRSTHDR(&whole);
        header->cmsg_level = SOL_SOCKET;
        header->cmsg_type = SCM_RIGHTS;
        header->cmsg_len = CMSG_LEN(sizeof(int));
        std::memcpy(CMSG_DATA(header), &fd, sizeof(int));
    }
    // Never waited on: a cage that reads nothing has no use for keys.
    ssize_t sent;
    do {
        sent = ::sendmsg(m_fd, &whole, MSG_NOSIGNAL | MSG_DONTWAIT);
    } while (sent < 0 && errno == EINTR);
    if (sent != message.size())
        hangUp();
}

#else

bool CageKeys::attach() {
    return true;
}

bool CageKeys::type(const QString &action) {
    Q_UNUSED(action)
    return false;
}

void CageKeys::close() {}

// Nothing waits to be sent: type() takes no key.
void CageKeys::sendKey(quint32) {}

#endif
