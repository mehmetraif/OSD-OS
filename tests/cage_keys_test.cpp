#include "modules/web_player/CageKeys.h"
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <cstring>

// What types a pad's buttons into the browser under cage, against a stand-in
// for cage: a server on a socket that says what it has and keeps what it is
// asked for, message by message, as Wayland's protocol writes them.

namespace {

struct Message {
    quint32 object = 0;
    quint16 opcode = 0;
    QByteArray body;
    quint32 number(int index) const {
        quint32 value = 0;
        if (body.size() >= (index + 1) * 4)
            std::memcpy(&value, body.constData() + index * 4, 4);
        return value;
    }
};

QByteArray word(quint32 value) {
    return QByteArray(reinterpret_cast<const char *>(&value), 4);
}
QByteArray words(const QByteArray &text) {
    return word(quint32(text.size() + 1)) + text + QByteArray(4 - text.size() % 4, '\0');
}
QByteArray message(quint32 object, quint16 opcode, const QByteArray &body) {
    return word(object) + word(quint32(body.size() + 8) << 16 | opcode) + body;
}

class StandInCage : public QObject {
public:
    StandInCage(const QString &path, bool withKeyboards) : m_withKeyboards(withKeyboards) {
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            ++connections;
            m_socket = m_server.nextPendingConnection();
            connect(m_socket, &QLocalSocket::readyRead, this, [this] { read(); });
        });
        listening = m_server.listen(path);
    }
    void say(const QByteArray &bytes) {
        m_socket->write(bytes);
        m_socket->flush();
    }
    // The keys typed: each a press and its release.
    QList<quint32> typed() const {
        QList<quint32> codes;
        for (qsizetype i = 0; i + 1 < asked.size(); ++i) {
            const Message &down = asked.at(i);
            const Message &up = asked.at(i + 1);
            if (down.object == 6 && down.opcode == 1 && down.number(2) == 1 && up.object == 6 && up.opcode == 1
                && up.number(2) == 0 && up.number(1) == down.number(1))
                codes << down.number(1);
        }
        return codes;
    }

    bool listening = false;
    int connections = 0;
    QList<Message> asked;

private:
    void read() {
        m_in += m_socket->readAll();
        while (m_in.size() >= 8) {
            quint32 header = 0;
            std::memcpy(&header, m_in.constData() + 4, 4);
            const int length = int(header >> 16);
            if (m_in.size() < length)
                return;
            Message one;
            std::memcpy(&one.object, m_in.constData(), 4);
            one.opcode = quint16(header & 0xffff);
            one.body = m_in.mid(8, length - 8);
            m_in.remove(0, length);
            asked << one;
            // sync: what cage has, in two writes that part a message.
            if (one.object == 1 && one.opcode == 0) {
                QByteArray has = message(2, 0, word(1) + words("wl_compositor") + word(5))
                                 + message(2, 0, word(7) + words("wl_seat") + word(8));
                if (m_withKeyboards)
                    has += message(2, 0, word(12) + words("zwp_virtual_keyboard_manager_v1") + word(1));
                has += message(3, 0, word(1));
                say(has.left(30));
                QTest::qWait(20);
                say(has.mid(30));
            }
        }
    }

    QLocalServer m_server;
    QLocalSocket *m_socket = nullptr;
    QByteArray m_in;
    bool m_withKeyboards;
};

} // namespace

class CageKeysTest : public QObject {
    Q_OBJECT
private:
    QTemporaryDir m_dir;
    QString where() const { return m_dir.filePath(QStringLiteral("wayland")); }
    void cageAt(const QByteArray &name) {
        QFile file(where());
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QFile::encodeName(m_dir.path()) + '\n' + name + '\n');
    }

private slots:
    void init() { QFile::remove(where()); }

    // No run, or one whose cage has gone: the key goes nowhere, and the next
    // looks again.
    void nothingToTypeInto() {
        CageKeys keys(where());
        QVERIFY(!keys.type(QStringLiteral("select")));
        cageAt("gone");
        QVERIFY(!keys.type(QStringLiteral("select")));
        QFile broken(where());
        QVERIFY(broken.open(QIODevice::WriteOnly));
        broken.write("only a line");
        broken.close();
        QVERIFY(!keys.type(QStringLiteral("select")));
    }

    // Typed at once, before cage has said what it has: one keyboard, made on
    // the first seat with a keymap and no modifier, then each key in turn.
    void typesTheActions() {
        StandInCage cage(m_dir.filePath(QStringLiteral("cage-1")), true);
        QVERIFY(cage.listening);
        cageAt("cage-1");
        CageKeys keys(where());
        for (const char *action : { "up", "down", "left", "right", "select", "back" })
            QVERIFY2(keys.type(QLatin1String(action)), action);
        QVERIFY(!keys.type(QStringLiteral("none")));
        QTRY_COMPARE(cage.typed(), (QList<quint32>{ 103, 108, 105, 106, 28, 158 }));
        QVERIFY(keys.type(QStringLiteral("play_pause")));
        QTRY_COMPARE(cage.typed().size(), 7);
        QCOMPARE(cage.typed().last(), 57u);
        QCOMPARE(cage.connections, 1);

        const auto asked = [&cage](quint32 object, quint16 opcode) {
            QList<Message> all;
            for (const Message &one : std::as_const(cage.asked)) {
                if (one.object == object && one.opcode == opcode)
                    all << one;
            }
            return all;
        };
        // The seat and the keyboards bound by the names cage gave them.
        QCOMPARE(asked(2, 0).size(), 2);
        QCOMPARE(asked(2, 0).at(0).number(0), 7u);
        QCOMPARE(asked(2, 0).at(1).number(0), 12u);
        QCOMPARE(asked(5, 0).size(), 1);
        QCOMPARE(asked(5, 0).at(0).number(0), 4u);
        QCOMPARE(asked(5, 0).at(0).number(1), 6u);
        QCOMPARE(asked(6, 0).size(), 1);
        QCOMPARE(asked(6, 0).at(0).number(0), 1u);
        QVERIFY(asked(6, 0).at(0).number(1) > 100);
        QCOMPARE(asked(6, 2).size(), 1);
        QCOMPARE(asked(6, 2).at(0).body, QByteArray(16, '\0'));
    }

    // A cage before 0.1.5, which takes no keyboard: asked once a run.
    void aCageWithoutKeyboards() {
        StandInCage cage(m_dir.filePath(QStringLiteral("cage-2")), false);
        cageAt("cage-2");
        CageKeys keys(where());
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("takes no virtual keyboard")));
        QVERIFY(keys.type(QStringLiteral("up")));
        QTRY_VERIFY(!keys.type(QStringLiteral("up")));
        QTest::qWait(50);
        QVERIFY(!keys.type(QStringLiteral("up")));
        QCOMPARE(cage.connections, 1);
        // The next run may have another.
        keys.close();
        QVERIFY(keys.type(QStringLiteral("up")));
        QTRY_COMPARE(cage.connections, 2);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("takes no virtual keyboard")));
        QTRY_VERIFY(!keys.type(QStringLiteral("up")));
    }

    // Each run has a cage of its own: closed, and refused, and found anew.
    void theNextRunsCage() {
        CageKeys keys(where());
        {
            StandInCage cage(m_dir.filePath(QStringLiteral("cage-3")), true);
            cageAt("cage-3");
            QVERIFY(keys.type(QStringLiteral("up")));
            QTRY_COMPARE(cage.typed(), (QList<quint32>{ 103 }));
            // An error: the connection is given up.
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("takes no keys from here: no such thing")));
            cage.say(message(1, 0, word(6) + word(0) + words("no such thing")));
            QTest::qWait(50);
            QVERIFY(keys.type(QStringLiteral("down")));
            QTRY_COMPARE(cage.connections, 2);
        }
        StandInCage cage(m_dir.filePath(QStringLiteral("cage-4")), true);
        cageAt("cage-4");
        keys.close();
        QVERIFY(keys.type(QStringLiteral("left")));
        QTRY_COMPARE(cage.typed(), (QList<quint32>{ 105 }));
    }
};

QTEST_GUILESS_MAIN(CageKeysTest)
#include "cage_keys_test.moc"
