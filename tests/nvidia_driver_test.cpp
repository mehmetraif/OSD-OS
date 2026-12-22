#include "system/NvidiaDriver.h"

#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>

// Settings → System → NVIDIA Driver (NvidiaDriver) against stand-ins for
// osdos-gpu.socket and the helper's status file, in a run folder of the
// test's own (OSDOS_RUN_DIR): there only on a PC with an NVIDIA card, what is
// asked for, one at a time, and the password MokManager asks for.
class NvidiaDriverTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_run;
    QLocalServer m_server;
    QStringList m_asked;
    QByteArray m_reply;

    void status(const QByteArray &json) {
        QVERIFY(QDir().mkpath(m_run.filePath(QStringLiteral("osdos-gpu"))));
        QFile file(m_run.filePath(QStringLiteral("osdos-gpu/status")));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(json);
    }

private slots:
    void initTestCase() {
        QVERIFY(m_run.isValid());
        qputenv("OSDOS_RUN_DIR", m_run.path().toUtf8());
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            QLocalSocket *socket = m_server.nextPendingConnection();
            connect(socket, &QLocalSocket::readyRead, socket, [this, socket] {
                m_asked << QString::fromUtf8(socket->readLine()).trimmed();
                socket->write(m_reply + '\n');
                socket->flush();
                socket->disconnectFromServer();
            });
        });
    }
    void cleanupTestCase() { qunsetenv("OSDOS_RUN_DIR"); }
    void init() {
        m_asked.clear();
        m_reply = "ok";
        if (!m_server.isListening())
            QVERIFY(m_server.listen(m_run.filePath(QStringLiteral("osdos-gpu.sock"))));
        status(R"({"card": "10de:2504", "driver": "nouveau", "state": "approval", "wanted": true})");
    }

    // No card of NVIDIA's, no status, or no helper: nothing to set.
    void notThere() {
        status(R"({"card": "", "driver": "", "state": "", "wanted": true})");
        NvidiaDriver other;
        QVERIFY(!other.available());
        QVERIFY(!other.setOn(false));
        QVERIFY(QFile::remove(m_run.filePath(QStringLiteral("osdos-gpu/status"))));
        QVERIFY(!NvidiaDriver().available());
        status(R"({"card": "10de:2504", "driver": "nvidia", "state": "nvidia", "wanted": true})");
        m_server.close();
        QVERIFY(!NvidiaDriver().available());
        QVERIFY(m_asked.isEmpty());
    }

    void approves() {
        m_reply = "ok 48213377";
        NvidiaDriver driver;
        QVERIFY(driver.available());
        QCOMPARE(driver.state(), QStringLiteral("approval"));
        QVERIFY(driver.approve());
        QVERIFY(driver.busy());
        // One at a time.
        QVERIFY(!driver.approve());
        QVERIFY(!driver.setOn(true));
        QTRY_VERIFY(!driver.busy());
        QCOMPARE(m_asked, QStringList{ QStringLiteral("approve") });
        QCOMPARE(driver.next(), QStringLiteral("approve"));
        QCOMPARE(driver.password(), QStringLiteral("48213377"));
    }

    void turnsOffAndOn() {
        status(R"({"card": "10de:2504", "driver": "nvidia", "state": "nvidia", "wanted": true})");
        NvidiaDriver driver;
        QVERIFY(driver.setOn(false));
        QTRY_COMPARE(driver.next(), QStringLiteral("off"));
        QVERIFY(driver.setOn(true));
        QTRY_COMPARE(driver.next(), QStringLiteral("on"));
        QVERIFY(driver.password().isEmpty());
        QCOMPARE(m_asked, (QStringList{ QStringLiteral("off"), QStringLiteral("on") }));
        // What runs now is what the PC started with.
        QCOMPARE(driver.state(), QStringLiteral("nvidia"));
    }

    void refused() {
        m_reply = "The PC didn't take the key";
        NvidiaDriver driver;
        QVERIFY(driver.approve());
        QTRY_COMPARE(driver.message(), QStringLiteral("The PC didn't take the key"));
        QVERIFY(driver.next().isEmpty());
        QVERIFY(driver.password().isEmpty());
        m_reply = "ok 11112222";
        QVERIFY(driver.approve());
        QVERIFY(driver.message().isEmpty());
        QTRY_COMPARE(driver.password(), QStringLiteral("11112222"));
    }
};

QTEST_GUILESS_MAIN(NvidiaDriverTest)
#include "nvidia_driver_test.moc"
