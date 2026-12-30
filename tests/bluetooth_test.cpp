// Settings → Network → Bluetooth's DETAILS (BluetoothManager::collectDetails())
// against a stand-in for journalctl: a shell script first on PATH that writes
// down that it started, writes two lines of a system log, one of them
// Bluetooth's, and stays as long as it is told (FAKE_JOURNAL_STAY).
#include "bluetooth/BluetoothManager.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

static const char kJournal[] = R"(#!/bin/sh
echo "start $$" >> "$FAKE_JOURNAL_LOG"
echo "[   12.000001] kernel: Bluetooth: hci0: BCM: firmware Patch file not found"
echo "[   13.000002] systemd[1]: Started Network Time Synchronization."
if [ -n "$FAKE_JOURNAL_STAY" ]; then exec sleep "$FAKE_JOURNAL_STAY"; fi
)";

class BluetoothTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_log;

    // The stand-in's starts, each its process id.
    QStringList starts() const {
        QFile f(m_log);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)
            .filter(QRegularExpression(QStringLiteral("^start "))).replaceInStrings(QStringLiteral("start "), QString());
    }
    static bool alive(const QString &pid) {
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        return stat.open(QIODevice::ReadOnly) && !QString::fromLatin1(stat.readAll()).contains(QStringLiteral(") Z "));
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        const QString bin = m_dir.path() + QStringLiteral("/bin");
        QVERIFY(QDir().mkpath(bin));
        QFile script(bin + QStringLiteral("/journalctl"));
        QVERIFY(script.open(QIODevice::WriteOnly));
        QVERIFY(script.write(kJournal) > 0);
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        qputenv("PATH", bin.toUtf8() + ':' + qgetenv("PATH"));
        m_log = m_dir.path() + QStringLiteral("/journal.log");
        qputenv("FAKE_JOURNAL_LOG", m_log.toUtf8());
    }

    void init() {
        QFile::remove(m_log);
        qputenv("FAKE_JOURNAL_STAY", "");
    }

    // The log read: its Bluetooth lines, the others left out.
    void logRead() {
        BluetoothManager manager;
        manager.collectDetails();
        QTRY_VERIFY_WITH_TIMEOUT(manager.details().contains(QStringLiteral("hci0: BCM: firmware Patch file not found")),
                                 3000);
        QVERIFY(!manager.details().contains(QStringLiteral("Network Time")));
        QVERIFY(!manager.details().contains(QStringLiteral("stopped reading")));
        QCOMPARE(starts().size(), 1);
    }

    // A Bluetooth input device connected (inputConnected, which the Arcade's
    // LAN games read): a pad, keyboard, mouse or remote that is connected;
    // not one only paired, nor a speaker. Without BlueZ (the test's), none.
    void inputConnected() {
        const auto device = [](const char *kind, bool connected) {
            return QVariantMap{ { QStringLiteral("kind"), QLatin1String(kind) },
                                { QStringLiteral("connected"), connected }, { QStringLiteral("paired"), true } };
        };
        QVERIFY(!BluetoothManager::hasInputConnected({}));
        QVERIFY(!BluetoothManager::hasInputConnected({ device("Gamepad", false), device("Audio", true) }));
        QVERIFY(!BluetoothManager::hasInputConnected({ device("", true), device("Phone", true) }));
        for (const char *kind : { "Gamepad", "Keyboard", "Mouse", "Keyboard+Mouse", "Remote", "Tablet" })
            QVERIFY2(BluetoothManager::hasInputConnected({ device("Audio", true), device(kind, true) }), kind);
        BluetoothManager manager;
        QVERIFY(!manager.inputConnected());
    }

    // Why BlueZ couldn't do as asked, in words: the codes it names a failed
    // connection by among them, none shown as it is, and a call that wasn't
    // answered in its time by what was asked, not always as a pairing.
    void whyItFailed_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("late");
        QTest::addColumn<QString>("says");
        const auto failed = [](const char *text, const char *says) {
            QTest::newRow(text) << "org.bluez.Error.Failed" << text << "" << says;
        };
        failed("br-connection-page-timeout", "no answer, is it on and close by?");
        failed("le-connection-timeout", "no answer, is it on and close by?");
        failed("br-connection-create-socket", "the connection failed, try again");
        failed("le-connection-abort-by-local", "the connection failed, try again");
        failed("br-connection-aborted-by-remote", "it turned the connection down");
        failed("br-connection-refused", "it turned the connection down");
        failed("br-connection-key-missing", "it has forgotten this pairing: forget it here and pair again");
        failed("br-connection-busy", "Bluetooth is busy with another device, try again");
        failed("br-connection-adapter-not-powered", "Bluetooth is off");
        failed("br-connection-profile-unavailable", "it offers nothing to connect to");
        failed("Page Timeout", "no answer, is it on, close by and in pairing mode?");
        failed("Something else", "Something else");
        const QString none = QStringLiteral("org.freedesktop.DBus.Error.NoReply");
        QTest::newRow("late, pairing") << none << "Did not receive a reply" << "pairing took too long" << "pairing took too long";
        QTest::newRow("late, another call") << none << "Did not receive a reply" << "" << "Bluetooth didn't answer, try again";
        QTest::newRow("declined") << "org.bluez.Error.AuthenticationRejected" << "" << "" << "pairing declined";
    }
    void whyItFailed() {
        QFETCH(QString, name);
        QFETCH(QString, text);
        QFETCH(QString, late);
        QFETCH(QString, says);
        QCOMPARE(BluetoothManager::failureText(name, text, late), says);
    }

    // A log that takes too long (a large journal on a slow card): a press
    // while it is read starts no second one; at the time limit what it wrote
    // by then is shown, with why there is no more, and it is ended. A press
    // after that reads it again.
    void slowLogStopped() {
        qputenv("FAKE_JOURNAL_STAY", "30");
        QTest::ignoreMessage(QtWarningMsg, "[Bluetooth] journalctl still reading after 5 s: stopped");
        BluetoothManager manager;
        manager.collectDetails();
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        const QString pid = starts().first();
        manager.collectDetails();
        manager.collectDetails();
        QTest::qWait(500);
        QCOMPARE(starts().size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(manager.details().contains(QStringLiteral("stopped reading the system log")), 8000);
        QVERIFY(manager.details().contains(QStringLiteral("hci0: BCM: firmware Patch file not found")));
        QTRY_VERIFY_WITH_TIMEOUT(!alive(pid), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(manager.findChildren<QProcess *>().isEmpty(), 3000);

        qputenv("FAKE_JOURNAL_STAY", "");
        manager.collectDetails();
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(manager.details().contains(QStringLiteral("hci0: BCM: firmware Patch file not found")),
                                 3000);
        QVERIFY(!manager.details().contains(QStringLiteral("stopped reading")));
    }
};

QTEST_GUILESS_MAIN(BluetoothTest)
#include "bluetooth_test.moc"
