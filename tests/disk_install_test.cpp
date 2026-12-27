#include "system/DiskInstall.h"

#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QVariantMap>

// Settings → System → Install to Disk (DiskInstall) against stand-ins for
// osdos-disk.socket and the helper's status file, in a run folder of the
// test's own (OSDOS_RUN_DIR): offered only where the socket is, the disks as
// the helper lists them, only one it listed and that can be used sent back,
// and where the installation has got to read until it ends.
class DiskInstallTest : public QObject {
    Q_OBJECT
    QTemporaryDir m_run;
    QLocalServer m_server;
    QStringList m_asked;
    // What the stand-in says next; empty closes without a word.
    QByteArray m_reply;

    static constexpr const char *kDisks =
        R"(ok {"disks": [)"
        R"({"name": "sda", "id": "0123456789abcdef", "model": "Example SSD", "size": 500107862016,)"
        R"( "bus": "SATA", "holds": "Windows", "why": ""},)"
        R"({"name": "sdb", "id": "fedcba9876543210", "model": "Small", "size": 4000000000,)"
        R"( "bus": "USB", "holds": "Files", "why": "Too small: OSD/OS needs 9 GB"}]})";

    void status(const QByteArray &json) {
        QVERIFY(QDir().mkpath(m_run.filePath(QStringLiteral("osdos-disk"))));
        QFile file(m_run.filePath(QStringLiteral("osdos-disk/status")));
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
                if (!m_reply.isEmpty())
                    socket->write(m_reply + '\n');
                socket->flush();
                socket->disconnectFromServer();
            });
        });
    }
    void cleanupTestCase() { qunsetenv("OSDOS_RUN_DIR"); }
    void init() {
        m_asked.clear();
        m_reply = kDisks;
        QFile::remove(m_run.filePath(QStringLiteral("osdos-disk/status")));
        if (!m_server.isListening())
            QVERIFY(m_server.listen(m_run.filePath(QStringLiteral("osdos-disk.sock"))));
    }

    // No socket (a Pi, a desktop, an installed PC): not offered, and nothing
    // is asked, whatever a status file says.
    void notOffered() {
        m_server.close();
        status(R"({"state": "running", "step": "Copying", "percent": 5})");
        DiskInstall disk;
        QVERIFY(!disk.available());
        QCOMPARE(disk.state(), QStringLiteral("idle"));
        disk.refresh();
        QVERIFY(!disk.install(QStringLiteral("sda"), QStringLiteral("0123456789abcdef")));
        QCOMPARE(disk.state(), QStringLiteral("idle"));
    }

    // From the ISO, mounted in the run folder, and not once it is on a disk.
    void live() {
        QVERIFY(!DiskInstall().live());
        QVERIFY(QDir().mkpath(m_run.filePath(QStringLiteral("osdos-iso/osdos"))));
        QFile system(m_run.filePath(QStringLiteral("osdos-iso/osdos/system.squashfs")));
        QVERIFY(system.open(QIODevice::WriteOnly));
        system.close();
        QVERIFY(DiskInstall().live());
        m_server.close();
        QVERIFY(!DiskInstall().live());
        QVERIFY(QDir(m_run.filePath(QStringLiteral("osdos-iso"))).removeRecursively());
    }

    void lists() {
        DiskInstall disk;
        QVERIFY(disk.available());
        disk.refresh();
        QCOMPARE(disk.state(), QStringLiteral("listing"));
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
        QCOMPARE(m_asked, QStringList{ QStringLiteral("list") });
        QCOMPARE(disk.disks().size(), 2);
        const QVariantMap first = disk.disks().first().toMap();
        QCOMPARE(first.value(QStringLiteral("model")).toString(), QStringLiteral("Example SSD"));
        QCOMPARE(first.value(QStringLiteral("size")).toLongLong(), 500107862016LL);
        QCOMPARE(first.value(QStringLiteral("holds")).toString(), QStringLiteral("Windows"));
        QVERIFY(disk.message().isEmpty());
    }

    // The helper's reason, said; no disks.
    void listRefused() {
        m_reply = "The system's own disk wasn't found";
        DiskInstall disk;
        disk.refresh();
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
        QVERIFY(disk.disks().isEmpty());
        QCOMPARE(disk.message(), QStringLiteral("The disks couldn't be listed: The system's own disk wasn't found"));
    }

    // Only a disk as it was listed, that can be used.
    void sendsOnlyAListedDisk() {
        DiskInstall disk;
        QVERIFY(!disk.install(QStringLiteral("sda"), QStringLiteral("0123456789abcdef")));
        disk.refresh();
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
        m_asked.clear();
        QVERIFY(!disk.install(QStringLiteral("sda"), QStringLiteral("fedcba9876543210")));
        QVERIFY(!disk.install(QStringLiteral("sdc"), QStringLiteral("0123456789abcdef")));
        QVERIFY(!disk.install(QStringLiteral("sdb"), QStringLiteral("fedcba9876543210")));
        QCOMPARE(disk.state(), QStringLiteral("ready"));
        QVERIFY(m_asked.isEmpty());
    }

    // Sent, then read from the status file until it has ended.
    void installs() {
        DiskInstall disk;
        disk.refresh();
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
        m_asked.clear();
        m_reply = "ok";
        status(R"({"state": "running", "step": "Copying OSD/OS and its settings", "percent": 12, "films": "left"})");
        QVERIFY(disk.install(QStringLiteral("sda"), QStringLiteral("0123456789abcdef")));
        QCOMPARE(disk.state(), QStringLiteral("running"));
        QCOMPARE(disk.percent(), 0);
        // No list, and no second one, while it runs.
        disk.refresh();
        QVERIFY(!disk.install(QStringLiteral("sda"), QStringLiteral("0123456789abcdef")));
        QTRY_COMPARE(disk.percent(), 12);
        QCOMPARE(m_asked, QStringList{ QStringLiteral("install sda 0123456789abcdef") });
        QCOMPARE(disk.step(), QStringLiteral("Copying OSD/OS and its settings"));
        status(R"({"state": "done", "step": "", "percent": 100, "films": "copied"})");
        QTRY_COMPARE(disk.state(), QStringLiteral("done"));
        QCOMPARE(disk.films(), QStringLiteral("copied"));
        QCOMPARE(disk.percent(), 100);
    }

    // Refused at once: why, and the disks can be listed again.
    void refused() {
        DiskInstall disk;
        disk.refresh();
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
        m_reply = "The disk has changed since: choose it again";
        QVERIFY(disk.install(QStringLiteral("sda"), QStringLiteral("0123456789abcdef")));
        QTRY_COMPARE(disk.state(), QStringLiteral("failed"));
        QCOMPARE(disk.message(), QStringLiteral("The disk has changed since: choose it again"));
        m_reply = kDisks;
        disk.refresh();
        QTRY_COMPARE(disk.state(), QStringLiteral("ready"));
    }

    // One running as the app starts again is followed; one that failed says
    // why.
    void followsOneAlreadyRunning() {
        status(R"({"state": "running", "step": "Copying films and games", "percent": 70})");
        DiskInstall disk;
        QCOMPARE(disk.state(), QStringLiteral("running"));
        QCOMPARE(disk.percent(), 70);
        status(R"({"state": "failed", "percent": 70, "why": "The disk is full"})");
        QTRY_COMPARE(disk.state(), QStringLiteral("failed"));
        QCOMPARE(disk.message(), QStringLiteral("The disk is full"));
        QVERIFY(m_asked.isEmpty());
    }
};

QTEST_GUILESS_MAIN(DiskInstallTest)
#include "disk_install_test.moc"
