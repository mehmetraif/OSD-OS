// Settings → Screen → Display Output on the image for PCs
// (src/display/DisplayOutput): the outputs /usr/lib/osdos/display lists
// (os/pc/files/display; tests/pc_display_test.py has the helper itself), one
// asked of it over osdos-display.socket for now, for the next start or to be
// powered off for, what is said when it takes none, and the new one kept or
// left again. The stand-in for the helper answers as it does, and moves what
// waits into its status.
#include "display/DisplayOutput.h"
#include "util/ExitCodes.h"

#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace {

const QString kVga = QStringLiteral("VGA-1@0000:01:00.0 240p");
const QString kHdmi = QStringLiteral("HDMI-A-2@0000:01:00.0 240p");
const QString kRange = QStringLiteral("15625-16200, 49.50-65.00, 2.000, 4.700, 8.000, 0.064, 0.192, 1.024, 0, 0, "
                                      "192, 288, 448, 576");

} // namespace

class DisplayOutputPcTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_run;
    QTemporaryDir m_data;
    QLocalServer m_server;
    QByteArray m_answer = "ok";
    QByteArrayList m_asked;

    QString statePath() const { return m_data.filePath(QStringLiteral("display-output.json")); }
    QJsonObject read(const QString &path) const {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    QString statusPath() const { return m_run.filePath(QStringLiteral("osdos-display/status")); }
    void write(const QJsonObject &status) const {
        QFile f(statusPath());
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(status).toJson());
    }
    // A start of the PC with this output in force.
    void started(const QString &now, const QString &monitor = QString()) {
        QJsonArray options;
        const QStringList all[] = { { QStringLiteral("auto"), QStringLiteral("Automatic") },
                                    { kVga, QStringLiteral("VGA 240p") }, { kHdmi, QStringLiteral("HDMI-2 240p") } };
        for (const QStringList &o : all)
            options << QJsonObject{ { "id", o[0] }, { "label", o[1] }, { "help", "Help" }, { "warning", "" } };
        write({ { "options", options }, { "now", now }, { "next", "" }, { "previous", "auto" },
                { "monitor", monitor } });
        m_asked.clear();
        m_answer = "ok";
    }
    // The app's event loop until it exits, and with which code: -1 for one
    // still running after three seconds. The timer goes with it: left behind,
    // it would end a later test's wait.
    int exitCode() const {
        QTimer limit;
        limit.setSingleShot(true);
        connect(&limit, &QTimer::timeout, qApp, [] { QCoreApplication::exit(-1); });
        limit.start(3000);
        return QCoreApplication::exec();
    }

private slots:
    void initTestCase() {
        QVERIFY(m_run.isValid() && m_data.isValid());
        QVERIFY(QDir(m_run.path()).mkdir(QStringLiteral("osdos-display")));
        qputenv("OSDOS_RUN_DIR", m_run.path().toUtf8());
        qputenv("OSDOS_BOOT_DIR", m_run.filePath(QStringLiteral("no-boot")).toUtf8());
        qputenv("OSDOS_AUTOSTART", "1");
        qputenv("OSDOS_LAUNCHER_API", "9");
        connect(&m_server, &QLocalServer::newConnection, this, [this] {
            QLocalSocket *c = m_server.nextPendingConnection();
            const auto take = [this, c] {
                if (!c->canReadLine())
                    return;
                const QByteArray asked = c->readLine().trimmed();
                m_asked << asked;
                if (m_answer == "ok") {
                    QJsonObject status = read(statusPath());
                    status["next"] = asked == status["now"].toString().toUtf8() ? QString() : QString::fromUtf8(asked);
                    write(status);
                }
                c->write(m_answer + '\n');
                c->flush();
                c->disconnectFromServer();
            };
            connect(c, &QLocalSocket::readyRead, c, take);
            take();
        });
        QVERIFY(m_server.listen(m_run.filePath(QStringLiteral("osdos-display.sock"))));
    }

    void init() {
        QFile::remove(statePath());
        started(QStringLiteral("auto"));
    }

    void theHelpersOutputsAreOffered() {
        DisplayOutput output(m_data.path());
        QVERIFY(output.available() && output.isPc());
        QVERIFY(output.nextStartAvailable() && output.powerOffAvailable());
        QCOMPARE(output.boardModel(), QStringLiteral("PC"));
        QCOMPARE(output.boardWord(), QStringLiteral("PC"));
        QCOMPARE(output.options().size(), 3);
        QCOMPARE(output.currentLabel(), QStringLiteral("Automatic"));
        QCOMPARE(output.monitor(), QString());
        QVERIFY(!output.confirmPending());
        QVERIFY(output.keepSeconds() > 30);  // the monitor is turned on by hand

        // One in force names its monitor's ranges, for Game's Own Mode.
        started(kVga, kRange);
        DisplayOutput vga(m_data.path());
        QCOMPARE(vga.currentLabel(), QStringLiteral("VGA 240p"));
        QCOMPARE(vga.monitor(), kRange);

        // A tube wherever a picture was put on for one, not on the display's
        // own but for a TV's.
        QVERIFY(DisplayOutput::isTube(kVga, QSize(1920, 240)));
        QVERIFY(DisplayOutput::isTube(kVga, QSize(1440, 480)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("auto"), QSize(1920, 1080)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("auto"), QSize(1024, 768)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("auto"), QSize(720, 480)));
    }

    // Only in the image's own session, with the socket to ask over and
    // something to choose.
    void notWithoutTheHelper() {
        qunsetenv("OSDOS_AUTOSTART");
        QVERIFY(!DisplayOutput(m_data.path()).available());
        qputenv("OSDOS_AUTOSTART", "1");
        write({ { "options", QJsonArray{ QJsonObject{ { "id", "auto" }, { "label", "Automatic" } } } }, { "now", "auto" } });
        QVERIFY(!DisplayOutput(m_data.path()).available());
        QVERIFY(QFile::remove(statusPath()));
        DisplayOutput none(m_data.path());
        QVERIFY(!none.available() && !none.isPc());
        QCOMPARE(none.boardWord(), QStringLiteral("Pi"));
    }

    void switchedToAtOnce() {
        DisplayOutput output(m_data.path());
        QVERIFY(!output.apply(QStringLiteral("auto")));            // in force
        QVERIFY(!output.apply(QStringLiteral("VGA-9@x 240p")));    // not offered
        QVERIFY(output.apply(kVga));
        QVERIFY(output.busy());
        QVERIFY(!output.apply(kHdmi));                             // one at a time
        QCOMPARE(exitCode(), exitcode::kReboot);
        QCOMPARE(m_asked, QByteArrayList{ kVga.toUtf8() });
        QCOMPARE(read(statePath()).value("to").toString(), kVga);

        // The next start is on it, and asks to be kept.
        started(kVga, kRange);
        DisplayOutput next(m_data.path());
        QVERIFY(next.confirmPending());
        QCOMPARE(next.previousLabel(), QStringLiteral("Automatic"));
        next.keep();
        QVERIFY(!DisplayOutput(m_data.path()).confirmPending());
    }

    void poweredOffForIt() {
        DisplayOutput output(m_data.path());
        QVERIFY(output.applyAndPowerOff(kHdmi));
        QCOMPARE(exitCode(), exitcode::kPowerOff);
        QCOMPARE(m_asked, QByteArrayList{ kHdmi.toUtf8() });
    }

    // Not kept: the output before it asked for and the PC restarted, even
    // where the helper says no, and what was left is said once it is back.
    void leftAgain() {
        for (const char *answer : { "ok", "something is wrong" }) {
            started(kVga, kRange);
            QFile f(statePath());
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(QJsonObject{ { "from", "Automatic" }, { "to", kVga } }).toJson());
            f.close();
            DisplayOutput output(m_data.path());
            QVERIFY(output.confirmPending());
            m_answer = answer;
            output.revert();
            output.revert();                                       // once
            QCOMPARE(exitCode(), exitcode::kReboot);
            QCOMPARE(m_asked, QByteArrayList{ "previous" });
            started(QStringLiteral("auto"));
            DisplayOutput back(m_data.path());
            QVERIFY(!back.confirmPending());
            QCOMPARE(back.notice(), QStringLiteral("Back to Automatic"));
            QCOMPARE(back.noticeDetail(), QStringLiteral("VGA 240p was not kept"));
        }
    }

    void refused() {
        m_answer = "no such output";
        DisplayOutput output(m_data.path());
        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        QVERIFY(output.apply(kVga));
        QCOMPARE(exitCode(), -1);                                  // the app goes on
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().at(0).toBool(), false);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("no such output"));
        QVERIFY(!output.busy());
        QVERIFY(!QFile::exists(statePath()));
    }

    void forTheNextStart() {
        DisplayOutput output(m_data.path());
        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        QVERIFY(output.applyAtNextStart(kVga));
        QVERIFY(finished.wait(3000));
        QCOMPARE(finished.first().at(0).toBool(), true);
        QCOMPARE(output.next(), kVga);
        QCOMPARE(output.nextLabel(), QStringLiteral("VGA 240p"));
        // The app started again before it: still waiting, nothing asked.
        DisplayOutput again(m_data.path());
        QCOMPARE(again.next(), kVga);
        QVERIFY(!again.confirmPending() && again.notice().isEmpty());
        // Taken back.
        QSignalSpy back(&again, &DisplayOutput::nextStartFinished);
        QVERIFY(again.applyAtNextStart(QStringLiteral("auto")));
        QVERIFY(back.wait(3000));
        QCOMPARE(again.next(), QString());
        QVERIFY(!QFile::exists(statePath()));
    }

    // The start after, not on it: the driver took none of it, or nothing was
    // drawn on it. Said, by its name while it is there to be chosen and by
    // its kind once its card is gone.
    void notTaken() {
        for (const auto &[id, label] : { std::pair(kVga, "VGA 240p"),
                                         std::pair(QStringLiteral("DVI-I-1@0000:09:00.0 25 kHz"), "DVI-I 25 kHz") }) {
            QFile f(statePath());
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write(QJsonDocument(QJsonObject{ { "from", "Automatic" }, { "to", id } }).toJson());
            f.close();
            DisplayOutput output(m_data.path());
            QVERIFY(!output.confirmPending());
            QCOMPARE(output.notice(), QStringLiteral("Still on Automatic"));
            QCOMPARE(output.noticeDetail(),
                     QStringLiteral("The display output couldn't be switched to %1").arg(QLatin1String(label)));
        }
    }
};

QTEST_GUILESS_MAIN(DisplayOutputPcTest)
#include "display_output_pc_test.moc"
