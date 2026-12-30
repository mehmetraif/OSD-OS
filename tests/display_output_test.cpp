// Settings → Screen → Display Output (src/display/DisplayOutput) against the image's
// own presets in a stand-in boot partition: the JAMMA preset is offered only
// where osdos-stop knows its code (launcher API 4), and is told apart from the
// others when it is in force. Switch and Power Off and At Next Start come with
// launcher API 5, the latter through a stand-in for osdos-display.socket; the
// JAMMA board's other modes with 6, JAMMA 480i at 640 across with 9. Each
// preset exits with the code osdos-stop writes it on. On a Pi 4, or the board
// OSDOS_BOARD_MODEL names (ctest's display_output_pi5 runs it as a Pi 5,
// display_output_pi3 as a Pi 3, whose outputs are a Pi 4's).
#include "display/DisplayOutput.h"
#include "modetest/GameMode.h"
#include "util/Board.h"
#include "util/ExitCodes.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

namespace {

QStringList ids(const QVariantList &options) {
    QStringList out;
    for (const QVariant &o : options)
        out << o.toMap().value(QStringLiteral("id")).toString();
    return out;
}

bool pi5() {
    return board::family() == board::Family::Pi5;
}

// A preset file's active width and height, its dpi_timings' first and sixth.
QString resolutionOf(const QString &presetPath) {
    QFile f(presetPath);
    if (!f.open(QIODevice::ReadOnly))
        return QString();
    static const QRegularExpression timings(QStringLiteral("^dpi_timings=(\\d+)(?: \\d+){4} (\\d+)"),
                                            QRegularExpression::MultilineOption);
    const QRegularExpressionMatch m = timings.match(QString::fromUtf8(f.readAll()));
    return m.hasMatch() ? m.captured(1) + QLatin1Char('x') + m.captured(2) : QString();
}

} // namespace

class DisplayOutputTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_boot;
    QTemporaryDir m_run;
    QTemporaryDir m_data;

    QString statePath() const { return m_data.filePath(QStringLiteral("display-output.json")); }
    QString atBootPath() const { return m_run.filePath(QStringLiteral("osdos-display-boot.txt")); }

    void inForce(const QString &id) {
        const QString path = m_boot.filePath(QStringLiteral("osdos-display.txt"));
        QFile::remove(path);
        QVERIFY(QFile::copy(m_boot.filePath(QStringLiteral("osdos-display-%1.txt").arg(id)), path));
        QFile::remove(atBootPath());
        QFile::remove(statePath());
    }

    QJsonObject state() const {
        QFile f(statePath());
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }

    // The presets with no exit code in display-presets.json.
    static QStringList uncodedPresets() {
        QFile json(QStringLiteral(PRESETS_DIR "/display-presets.json"));
        QStringList out;
        if (!json.open(QIODevice::ReadOnly))
            return out;
        const QJsonArray presets = QJsonDocument::fromJson(json.readAll()).object().value(QStringLiteral("presets")).toArray();
        for (const QJsonValue &p : presets) {
            if (!p.toObject().contains(QStringLiteral("exitCode")))
                out << p.toObject().value(QStringLiteral("id")).toString();
        }
        return out;
    }

    // osdos-display.socket as the image has it, osdos-stop next-start behind
    // it: the output in force kept in /run once, the named preset written,
    // and the answer. With `answer` set, that instead, and nothing written;
    // `silent`, written and no answer, as when it comes too late.
    struct StopHelper {
        DisplayOutputTest *test;
        QLocalServer server;
        QByteArray answer;
        bool silent = false;
        QByteArrayList asked;

        explicit StopHelper(DisplayOutputTest *t) : test(t) {
            QLocalServer::removeServer(t->m_run.filePath(QStringLiteral("osdos-display.sock")));
            server.listen(t->m_run.filePath(QStringLiteral("osdos-display.sock")));
            QObject::connect(&server, &QLocalServer::newConnection, &server, [this] {
                QLocalSocket *c = server.nextPendingConnection();
                const auto take = [this, c] {
                    if (!c->canReadLine())
                        return;
                    const QByteArray id = c->readLine().trimmed();
                    asked << id;
                    if (answer.isEmpty()) {
                        const QString written = test->m_boot.filePath(QStringLiteral("osdos-display.txt"));
                        if (!QFile::exists(test->atBootPath()))
                            QFile::copy(written, test->atBootPath());
                        QFile::remove(written);
                        QFile::copy(test->m_boot.filePath(QStringLiteral("osdos-display-%1.txt")
                                                              .arg(QString::fromLatin1(id))), written);
                    }
                    if (!silent) {
                        c->write(answer.isEmpty() ? QByteArray("ok\n") : answer + '\n');
                        c->flush();
                    }
                    c->disconnectFromServer();
                };
                // The line may be there already, before readyRead could say so.
                QObject::connect(c, &QLocalSocket::readyRead, c, take);
                take();
            });
        }
    };

private slots:
    void initTestCase() {
        QVERIFY(m_boot.isValid() && m_data.isValid());
        const QDir presets(QStringLiteral(PRESETS_DIR));
        const QStringList files = presets.entryList({ QStringLiteral("osdos-display-*.txt") });
        QVERIFY(files.contains(QStringLiteral("osdos-display-jamma-240p.txt")));
        for (const QString &f : files)
            QVERIFY(QFile::copy(presets.filePath(f), m_boot.filePath(f)));
        QVERIFY(m_run.isValid());
        qputenv("OSDOS_BOOT_DIR", m_boot.path().toUtf8());
        qputenv("OSDOS_RUN_DIR", m_run.path().toUtf8());
        if (!qEnvironmentVariableIsSet("OSDOS_BOARD_MODEL"))
            qputenv("OSDOS_BOARD_MODEL", "Raspberry Pi 4 Model B Rev 1.5");
        QVERIFY(board::family() == board::Family::Pi4 || board::family() == board::Family::Pi3 || pi5());
        qputenv("OSDOS_AUTOSTART", "1");
    }

    void jammaNeedsLauncherApi4() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "3");
        DisplayOutput api3(m_data.path());
        QVERIFY(api3.available());
        QVERIFY(ids(api3.options()).contains(QStringLiteral("scart-rgb-ntsc")));
        QVERIFY(!ids(api3.options()).contains(QStringLiteral("jamma-240p")));

        qputenv("OSDOS_LAUNCHER_API", "4");
        DisplayOutput api4(m_data.path());
        const QStringList offered = ids(api4.options());
        QCOMPARE(offered.last(), QStringLiteral("jamma-240p"));
        QCOMPARE(api4.options().last().toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("JAMMA 720x240"));
        // Beside the board's own: a Pi 5's GPIO composite, a Pi 4's 240p SCART.
        QCOMPARE(offered.contains(QStringLiteral("crt-gpio-ntsc")), pi5());
        QCOMPARE(offered.contains(QStringLiteral("scart-rgb-240p")), !pi5());
    }

    // The JAMMA board's other modes come with launcher API 6, after JAMMA
    // 240p: interlaced ones on a Pi 4 alone, the 25 and 31 kHz monitors'
    // with what they risk on a 15 kHz one.
    void jammaModesNeedLauncherApi6() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "5");
        DisplayOutput api5(m_data.path());
        QCOMPARE(ids(api5.options()).last(), QStringLiteral("jamma-240p"));

        qputenv("OSDOS_LAUNCHER_API", "6");
        DisplayOutput api6(m_data.path());
        const QStringList offered = ids(api6.options());
        QStringList jamma;
        for (const QString &id : offered) {
            if (id.startsWith(QLatin1String("jamma-")))
                jamma << id;
        }
        QStringList expected{ "jamma-240p", "jamma-240p-native", "jamma-240p-super", "jamma-288p",
                              "jamma-288p-super", "jamma-480i", "jamma-576i", "jamma-25k", "jamma-31k" };
        if (pi5()) {
            expected.removeAll(QStringLiteral("jamma-480i"));
            expected.removeAll(QStringLiteral("jamma-576i"));
        }
        QCOMPARE(jamma, expected);
        // 480i at 640 across with launcher API 9, beside the other 480i:
        // not on a Pi 5, which can't interlace beside the board's I2C.
        QVERIFY(!offered.contains(QStringLiteral("jamma-480i-640")));
        qputenv("OSDOS_LAUNCHER_API", "9");
        QStringList api9;
        for (const QVariant &o : DisplayOutput(m_data.path()).options()) {
            const QVariantMap m = o.toMap();
            const QString id = m.value("id").toString();
            if (id.startsWith(QLatin1String("jamma-")))
                api9 << id;
            // Named as the others are, its resolution its preset's.
            if (id == QLatin1String("jamma-480i-640")) {
                QCOMPARE(resolutionOf(m_boot.filePath(QStringLiteral("osdos-display-jamma-480i-640.txt"))),
                         QStringLiteral("640x480"));
                QCOMPARE(m.value("label").toString(), QStringLiteral("JAMMA 640x480i"));
            }
        }
        if (!pi5())
            expected.insert(expected.indexOf(QStringLiteral("jamma-480i")) + 1, QStringLiteral("jamma-480i-640"));
        QCOMPARE(api9, expected);
        qputenv("OSDOS_LAUNCHER_API", "6");
        QString warning25, warning31, warning240;
        for (const QVariant &o : api6.options()) {
            const QVariantMap m = o.toMap();
            if (m.value("id") == "jamma-25k") warning25 = m.value("warning").toString();
            if (m.value("id") == "jamma-31k") warning31 = m.value("warning").toString();
            if (m.value("id") == "jamma-240p") warning240 = m.value("warning").toString();
            // Each has its line for the chooser.
            QVERIFY2(!m.value("help").toString().isEmpty(), qPrintable(m.value("id").toString()));
            // Each named by what tells it apart first: a 15 kHz mode by its
            // preset's resolution (an i after an interlaced one's), the 25
            // and 31 kHz ones by their rate, then their resolution.
            const QString id = m.value("id").toString();
            if (!id.startsWith(QLatin1String("jamma-")))
                continue;
            const QString resolution = resolutionOf(m_boot.filePath(QStringLiteral("osdos-display-%1.txt").arg(id)));
            QVERIFY2(!resolution.isEmpty(), qPrintable(id));
            const bool interlaced = id.contains(QLatin1String("480i")) || id.contains(QLatin1String("576i"));
            const QString expected = (id == "jamma-25k" ? QStringLiteral("JAMMA 25 kHz ")
                                      : id == "jamma-31k" ? QStringLiteral("JAMMA 31 kHz ") : QStringLiteral("JAMMA "))
                                     + resolution + (interlaced ? "i" : "");
            QCOMPARE(m.value("label").toString(), expected);
        }
        QVERIFY(warning25.contains(QLatin1String("25 kHz")) && warning25.contains(QLatin1String("15 kHz")));
        QVERIFY(warning31.contains(QLatin1String("31 kHz")) && warning31.contains(QLatin1String("15 kHz")));
        QCOMPARE(warning240, QString());

        // In force, told apart from the others.
        inForce(QStringLiteral("jamma-31k"));
        DisplayOutput on31(m_data.path());
        QCOMPARE(on31.current(), QStringLiteral("jamma-31k"));
        QCOMPARE(on31.currentLabel(), QStringLiteral("JAMMA 31 kHz 640x480"));
        QVERIFY(DisplayOutput::isTube(on31.current(), QSize(640, 480)));
    }

    void jammaInForceIsKnown() {
        inForce(QStringLiteral("jamma-240p"));
        qputenv("OSDOS_LAUNCHER_API", "4");
        DisplayOutput output(m_data.path());
        QCOMPARE(output.current(), QStringLiteral("jamma-240p"));
        QCOMPARE(output.currentLabel(), QStringLiteral("JAMMA 720x240"));
    }

    // These before any test that switches: QCoreApplication::exit(),
    // which apply() and applyAndPowerOff() end with, has every event loop
    // after it in this process return at once, QSignalSpy::wait()'s too.
    void atNextStartWaitsForTheNextStart() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "5");
        StopHelper helper(this);
        DisplayOutput output(m_data.path());
        QVERIFY(output.nextStartAvailable());
        // Nothing to take back yet.
        QVERIFY(!output.applyAtNextStart(QStringLiteral("hdmi")));

        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        QVERIFY(output.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(output.busy());
        // One at a time: the other is told so, then how the first went.
        QVERIFY(!output.applyAtNextStart(QStringLiteral("scart-rgb-ntsc")));
        QVERIFY(finished.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 5000);
        QCOMPARE(finished.first().at(0).toBool(), false);
        QVERIFY(finished.first().at(1).toString().contains(QStringLiteral("still being written")));
        QCOMPARE(finished.last().at(0).toBool(), true);
        QCOMPARE(helper.asked, QByteArrayList{ "jamma-240p" });
        QVERIFY(!output.busy());
        QCOMPARE(output.current(), QStringLiteral("hdmi"));
        QCOMPARE(output.next(), QStringLiteral("jamma-240p"));
        QCOMPARE(output.nextLabel(), QStringLiteral("JAMMA 720x240"));
        QCOMPARE(state().value(QStringLiteral("from")).toString(), QStringLiteral("HDMI"));
        QCOMPARE(state().value(QStringLiteral("to")).toString(), QStringLiteral("jamma-240p"));

        // OSD/OS started again in the same boot: still on HDMI, JAMMA still
        // waiting, nothing asked.
        DisplayOutput again(m_data.path());
        QCOMPARE(again.current(), QStringLiteral("hdmi"));
        QCOMPARE(again.next(), QStringLiteral("jamma-240p"));
        QVERIFY(!again.confirmPending() && again.notice().isEmpty());
        QVERIFY(QFile::exists(statePath()));

        // Taken back: HDMI at the next start too, nothing left to ask there.
        QSignalSpy back(&again, &DisplayOutput::nextStartFinished);
        QVERIFY(again.applyAtNextStart(QStringLiteral("hdmi")));
        QVERIFY(back.wait(5000));
        QCOMPARE(back.first().at(0).toBool(), true);
        QCOMPARE(again.next(), QString());
        QVERIFY(!QFile::exists(statePath()));

        // Written again, then the next start, /run empty again: the new
        // output asks to be kept, and names the one it would go back to.
        QVERIFY(again.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(back.wait(5000));
        QFile::remove(atBootPath());
        DisplayOutput nextStart(m_data.path());
        QCOMPARE(nextStart.current(), QStringLiteral("jamma-240p"));
        QCOMPARE(nextStart.next(), QString());
        QVERIFY(nextStart.confirmPending());
        QCOMPARE(nextStart.previousLabel(), QStringLiteral("HDMI"));
        nextStart.keep();
        QVERIFY(!QFile::exists(statePath()));
    }

    void atNextStartSaysWhyNot() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "5");
        StopHelper helper(this);
        helper.answer = "the preset isn't on the boot partition";
        DisplayOutput output(m_data.path());
        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        QVERIFY(output.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().at(0).toBool(), false);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("the preset isn't on the boot partition"));
        QCOMPARE(output.next(), QString());
        QVERIFY(!output.busy());
        QVERIFY(!QFile::exists(statePath()));

        // The socket gone between: why, and nothing noted.
        helper.server.close();
        QVERIFY(output.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(finished.count() == 2 || finished.wait(5000));
        QCOMPARE(finished.last().at(0).toBool(), false);
        QVERIFY(!finished.last().at(1).toString().isEmpty());
        QVERIFY(!QFile::exists(statePath()));
    }

    // The switch can't be noted (a full card): not done, now or for the next
    // start, and said why rather than nothing.
    void notNotedIsSaid() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "5");
        StopHelper helper(this);
        DisplayOutput output(m_data.path());
        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        // A folder where the note goes: no file can take its place.
        QVERIFY(QDir().mkpath(statePath() + QStringLiteral("/full")));
        const auto cleared = qScopeGuard([this] { QDir(statePath()).removeRecursively(); });
        for (const bool nextStart : { true, false }) {
            finished.clear();
            QVERIFY(!(nextStart ? output.applyAtNextStart(QStringLiteral("jamma-240p"))
                                : output.apply(QStringLiteral("jamma-240p"))));
            QVERIFY(finished.isEmpty());
            QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 2000);
            QCOMPARE(finished.first().at(0).toBool(), false);
            QCOMPARE(finished.first().at(1).toString(), QStringLiteral("the card is full, or can't be written"));
        }
        QVERIFY(!output.busy());
        QVERIFY(helper.asked.isEmpty());
    }

    void atNextStartWithoutAnAnswer() {
        // Written, and the answer lost: still asked about at the next start.
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "5");
        StopHelper helper(this);
        helper.silent = true;
        DisplayOutput output(m_data.path());
        QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
        QVERIFY(output.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().at(0).toBool(), false);
        QCOMPARE(output.next(), QStringLiteral("jamma-240p"));
        QCOMPARE(state().value(QStringLiteral("to")).toString(), QStringLiteral("jamma-240p"));
        QFile::remove(atBootPath());
        DisplayOutput nextStart(m_data.path());
        QVERIFY(nextStart.confirmPending());
        QCOMPARE(nextStart.previousLabel(), QStringLiteral("HDMI"));
    }

    // A preset without an exit code of its own: written through the socket
    // first, under its name, then the app exits to reboot or power off. A no
    // leaves the app going on, and says so.
    void switchedToThroughTheSocket() {
        qputenv("OSDOS_LAUNCHER_API", "14");
        inForce(QStringLiteral("hdmi"));
        StopHelper helper(this);
        {
            helper.answer = "the preset isn't on the boot partition";
            DisplayOutput output(m_data.path());
            QSignalSpy finished(&output, &DisplayOutput::nextStartFinished);
            QVERIFY(output.apply(QStringLiteral("hdmi-1024x768")));
            QVERIFY(output.busy());
            QVERIFY(finished.wait(5000));
            QCOMPARE(finished.first().at(0).toBool(), false);
            QVERIFY(!output.busy());
            QVERIFY(!QFile::exists(statePath()));
        }
        helper.answer.clear();
        helper.asked.clear();
        for (const bool off : { false, true }) {
            inForce(QStringLiteral("hdmi"));
            DisplayOutput output(m_data.path());
            // The app's own loop, which exit() ends with the code.
            QTimer::singleShot(0, &output, [&output, off] {
                off ? output.applyAndPowerOff(QStringLiteral("jamma-288p-native"))
                    : output.apply(QStringLiteral("jamma-288p-native"));
            });
            QTimer::singleShot(5000, &output, [] { QCoreApplication::exit(-1); });
            QCOMPARE(QCoreApplication::exec(), off ? exitcode::kPowerOff : exitcode::kReboot);
            QCOMPARE(state().value(QStringLiteral("from")).toString(), QStringLiteral("HDMI"));
            QCOMPARE(state().value(QStringLiteral("to")).toString(), QStringLiteral("jamma-288p-native"));
        }
        QCOMPARE(helper.asked, (QByteArrayList{ "jamma-288p-native", "jamma-288p-native" }));
        // The next start: on it, and asked to be kept.
        QFile::remove(atBootPath());
        DisplayOutput nextStart(m_data.path());
        QCOMPARE(nextStart.current(), QStringLiteral("jamma-288p-native"));
        QVERIFY(nextStart.confirmPending());
        nextStart.keep();
    }

    void choosingJammaLeavesItsWayBack() {
        inForce(QStringLiteral("scart-rgb-ntsc"));
        qputenv("OSDOS_LAUNCHER_API", "4");
        DisplayOutput output(m_data.path());
        QVERIFY(output.apply(QStringLiteral("jamma-240p")));
        QFile state(m_data.filePath(QStringLiteral("display-output.json")));
        QVERIFY(state.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(state.readAll()).object();
        QCOMPARE(o.value(QStringLiteral("from")).toString(), QStringLiteral("SCART RGB 720x480i"));
        QCOMPARE(o.value(QStringLiteral("to")).toString(), QStringLiteral("jamma-240p"));
        state.close();
        QFile::remove(state.fileName());
        // Not with a launcher that wouldn't know the code.
        qputenv("OSDOS_LAUNCHER_API", "3");
        DisplayOutput older(m_data.path());
        QVERIFY(!older.apply(QStringLiteral("jamma-240p")));
    }

    void powerOffNeedsLauncherApi5() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "4");
        DisplayOutput api4(m_data.path());
        QVERIFY(!api4.powerOffAvailable() && !api4.nextStartAvailable());
        QVERIFY(!api4.applyAndPowerOff(QStringLiteral("jamma-240p")));
        QVERIFY(!QFile::exists(statePath()));

        qputenv("OSDOS_LAUNCHER_API", "5");
        DisplayOutput api5(m_data.path());
        QVERIFY(api5.powerOffAvailable());
        // No socket: no At Next Start.
        QVERIFY(!api5.nextStartAvailable());
        QVERIFY(!api5.applyAtNextStart(QStringLiteral("jamma-240p")));
        QVERIFY(api5.applyAndPowerOff(QStringLiteral("jamma-240p")));
        QCOMPARE(state().value(QStringLiteral("from")).toString(), QStringLiteral("HDMI"));
        QCOMPARE(state().value(QStringLiteral("to")).toString(), QStringLiteral("jamma-240p"));
    }

    // A tube, whose pixels aren't square: every preset but HDMI's, whatever
    // its mode, on a screen of a tube's lines (not the HDMI screen a Pi 5
    // falls back to), and HDMI's on an SD TV's mode, which a set shows 4:3;
    // without one, a TV's modes and not a small panel's.
    void tubes() {
        QVERIFY(DisplayOutput::isTube(QStringLiteral("jamma-240p"), QSize(720, 240)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("crt-pal"), QSize(720, 576)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("crt-ntsc"), QSize(1920, 1080)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("hdmi"), QSize(720, 480)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("hdmi"), QSize(720, 576)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("hdmi"), QSize(640, 480)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("hdmi"), QSize(1280, 720)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("hdmi"), QSize(1920, 1080)));
        // HDMI's 4:3 modes: square pixels, as the monitor has them.
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("hdmi-640x480"), QSize(640, 480)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("hdmi-1024x768"), QSize(1024, 768)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("jamma-31k-480p"), QSize(720, 480)));
        QVERIFY(DisplayOutput::isTube(QStringLiteral("scart-rgb-576i-768"), QSize(768, 576)));
        QVERIFY(DisplayOutput::isTube(QString(), QSize(720, 480)));
        QVERIFY(DisplayOutput::isTube(QString(), QSize(720, 576)));
        QVERIFY(DisplayOutput::isTube(QString(), QSize(720, 240)));
        QVERIFY(DisplayOutput::isTube(QString(), QSize(1920, 240)));
        QVERIFY(!DisplayOutput::isTube(QString(), QSize(480, 272)));
        QVERIFY(!DisplayOutput::isTube(QString(), QSize(800, 480)));
        QVERIFY(!DisplayOutput::isTube(QString(), QSize(1920, 1080)));
        QVERIFY(!DisplayOutput::isTube(QStringLiteral("jamma-240p"), QSize()));
    }

    // The monitor a preset is for, where a game may be shown on a video
    // mode of its own: the JAMMA presets for a 15 kHz arcade monitor name
    // Switchres's arcade_15, and no other preset names any. Each of them is
    // itself on a line rate of that monitor's (the Pi 5's timing and the
    // firmware's alike), every mode made for a game within its ranges may
    // be shown on a screen that is on that preset (modetest::safeFor()),
    // and none on a screen that is on the 25 or 31 kHz presets, whatever
    // anyone names for them.
    void monitorsOfThePresets() {
        const QStringList arcade{ QStringLiteral("jamma-240p"), QStringLiteral("jamma-240p-native"),
                                  QStringLiteral("jamma-240p-super"), QStringLiteral("jamma-288p"),
                                  QStringLiteral("jamma-288p-super"), QStringLiteral("jamma-480i"),
                                  QStringLiteral("jamma-480i-640"), QStringLiteral("jamma-576i"),
                                  QStringLiteral("jamma-288p-native"), QStringLiteral("jamma-576i-768") };
        // A preset's own line rate: its Pi 5 timing (the overlay's clock and
        // its hactive, hfp, hsync and hbp) where it has one, and its
        // firmware's (dpi_timings).
        const auto lineRates = [](const QString &id) {
            QFile f(QStringLiteral(PRESETS_DIR "/osdos-display-") + id + QStringLiteral(".txt"));
            QList<double> rates;
            if (!f.open(QIODevice::ReadOnly))
                return rates;
            const QString text = QString::fromUtf8(f.readAll());
            const QRegularExpressionMatch clock =
                QRegularExpression(QStringLiteral("clock-frequency=(\\d+)")).match(text);
            const QRegularExpressionMatch h = QRegularExpression(
                QStringLiteral("dtparam=hactive=(\\d+),hfp=(\\d+),hsync=(\\d+),hbp=(\\d+)")).match(text);
            if (clock.hasMatch() && h.hasMatch())
                rates << clock.captured(1).toDouble()
                             / (h.captured(1).toInt() + h.captured(2).toInt() + h.captured(3).toInt() + h.captured(4).toInt());
            const QRegularExpressionMatch dpi = QRegularExpression(
                QStringLiteral("dpi_timings=(\\d+) \\d+ (\\d+) (\\d+) (\\d+) (?:\\d+ ){10}(\\d+) ")).match(text);
            if (dpi.hasMatch())
                rates << dpi.captured(5).toDouble() / (dpi.captured(1).toInt() + dpi.captured(2).toInt()
                                                       + dpi.captured(3).toInt() + dpi.captured(4).toInt());
            return rates;
        };
        modetest::MonitorRange range;
        std::string why;
        QVERIFY(modetest::parseMonitorRange(modetest::kArcade15, &range, &why));
        // Games' modes across the range: 224 lines at a Neo Geo's rate, 240
        // at 60 Hz, 256 at R-Type's, PAL's 288 at 50.
        QList<modetest::ModeLine> modes;
        for (const auto &[lines, refresh] : { std::pair{ 224, 59.185606 }, std::pair{ 240, 60.0 },
                                              std::pair{ 256, 55.017606 }, std::pair{ 288, 50.0 } }) {
            modetest::ModeLine mode;
            QVERIFY2(modetest::modeFor(1920, lines, refresh, range, &mode, &why), why.c_str());
            modes << mode;
        }
        QFile json(QStringLiteral(PRESETS_DIR "/display-presets.json"));
        QVERIFY(json.open(QIODevice::ReadOnly));
        const QJsonObject all = QJsonDocument::fromJson(json.readAll()).object();
        QCOMPARE(all.value(QStringLiteral("monitors")).toObject().value(QStringLiteral("arcade_15")).toString(),
                 QString::fromLatin1(modetest::kArcade15));
        int named = 0;
        for (const QJsonValue &v : all.value(QStringLiteral("presets")).toArray()) {
            const QString id = v.toObject().value(QStringLiteral("id")).toString();
            const QByteArray name = id.toUtf8();
            const QString monitor = DisplayOutput::monitorOf(id);
            const QList<double> rates = lineRates(id);
            if (!arcade.contains(id)) {
                QVERIFY2(monitor.isEmpty(), name.constData());
                QVERIFY2(!v.toObject().contains(QStringLiteral("monitor")), name.constData());
                // A game's 15 kHz mode on a monitor on 25 or 31 kHz: never.
                for (double rate : rates) {
                    if (rate < 20000)
                        continue;
                    for (const modetest::ModeLine &mode : std::as_const(modes))
                        QVERIFY2(!modetest::safeFor(mode, rate, &why), name.constData());
                }
                continue;
            }
            ++named;
            QCOMPARE(monitor, QString::fromLatin1(modetest::kArcade15));
            QVERIFY2(!rates.isEmpty(), name.constData());
            for (double rate : rates) {
                QVERIFY2(rate >= range.hfreqMin && rate <= range.hfreqMax,
                         qPrintable(QStringLiteral("%1 is on %2 Hz").arg(id).arg(rate)));
                for (const modetest::ModeLine &mode : std::as_const(modes))
                    QVERIFY2(modetest::safeFor(mode, rate, &why), why.c_str());
            }
        }
        QCOMPARE(named, int(arcade.size()));
        // The 25 and 31 kHz presets were looked at.
        QVERIFY(lineRates(QStringLiteral("jamma-31k")).value(0) > 31000);
        QVERIFY(lineRates(QStringLiteral("jamma-25k")).value(0) > 24000);
        QVERIFY(lineRates(QStringLiteral("jamma-31k-480p")).value(0) > 31000);
        QVERIFY(lineRates(QStringLiteral("jamma-31k-576p")).value(0) > 31000);
        QVERIFY(lineRates(QStringLiteral("jamma-25k-512")).value(0) > 24000);
        // No preset, and one that isn't.
        QCOMPARE(DisplayOutput::monitorOf(QString()), QString());
        QCOMPARE(DisplayOutput::monitorOf(QStringLiteral("jamma-720p")), QString());
    }

    // Every preset, by name, on the boards that have its output: composite
    // from GPIO on a Pi 5 alone, the AV jack's and the TV pads' composite on
    // none of the keyboard models, SCART RGB's 240p and 288p and JAMMA's
    // interlaced modes not on a Pi 5.
    // Each board's family by its model's name: a keyboard model its Pi's, a
    // Compute Module the Pi of its chip (and known as one), anything else none.
    void familiesByModel() {
        const QList<QPair<const char *, board::Family>> models{
            { "Raspberry Pi 5 Model B Rev 1.0", board::Family::Pi5 },
            { "Raspberry Pi 500 Rev 1.0", board::Family::Pi5 },
            { "Raspberry Pi Compute Module 5 Rev 1.0", board::Family::Pi5 },
            { "Raspberry Pi 4 Model B Rev 1.5", board::Family::Pi4 },
            { "Raspberry Pi 400 Rev 1.0", board::Family::Pi4 },
            { "Raspberry Pi Compute Module 4 Rev 1.0", board::Family::Pi4 },
            { "Raspberry Pi Compute Module 4S Rev 1.0", board::Family::Pi4 },
            { "Raspberry Pi 3 Model B Plus Rev 1.3", board::Family::Pi3 },
            { "Raspberry Pi Compute Module 3 Plus Rev 1.0", board::Family::Pi3 },
            { "Raspberry Pi Zero 2 W Rev 1.0", board::Family::Other },
            { "", board::Family::Other },
        };
        for (const auto &[model, family] : models) {
            QCOMPARE(board::familyOf(QLatin1String(model)), family);
            QCOMPARE(board::isComputeModuleModel(QLatin1String(model)),
                     QByteArray(model).startsWith("Raspberry Pi Compute Module"));
        }
    }

    // How finely the menus' effects are drawn on each: a Pi 4 or older the
    // least, a Pi 5 or another ARM board more, a PC or a Mac the most.
    void gpuPowerByFamily() {
        QCOMPARE(board::gpuPowerOf(board::Family::Pi3, true), 0);
        QCOMPARE(board::gpuPowerOf(board::Family::Pi4, true), 0);
        QCOMPARE(board::gpuPowerOf(board::Family::Pi5, true), 1);
        QCOMPARE(board::gpuPowerOf(board::Family::Other, true), 1);
        QCOMPARE(board::gpuPowerOf(board::Family::Other, false), 2);
    }

    // Each by its name, those without an exit code of their own from launcher
    // API 14, with osdos-display.socket there.
    void presetsOnTheirBoards() {
        inForce(QStringLiteral("hdmi"));
        const QList<QPair<QString, QString>> all{
            { "hdmi", "HDMI" },
            { "hdmi-640x480", "HDMI 640x480" },
            { "hdmi-800x600", "HDMI 800x600" },
            { "hdmi-1024x768", "HDMI 1024x768" },
            { "hdmi-1152x864", "HDMI 1152x864" },
            { "hdmi-1280x960", "HDMI 1280x960" },
            { "hdmi-1400x1050", "HDMI 1400x1050" },
            { "hdmi-1600x1200", "HDMI 1600x1200" },
            { "crt-ntsc", "Composite NTSC" },
            { "crt-pal", "Composite PAL" },
            { "crt-gpio-ntsc", "GPIO NTSC" },
            { "crt-gpio-pal", "GPIO PAL" },
            { "scart-rgb-ntsc", "SCART RGB 720x480i" },
            { "scart-rgb-480i-640", "SCART RGB 640x480i" },
            { "scart-rgb-pal", "SCART RGB 720x576i" },
            { "scart-rgb-576i-768", "SCART RGB 768x576i" },
            { "scart-rgb-240p", "SCART RGB 720x240" },
            { "scart-rgb-240p-320", "SCART RGB 320x240" },
            { "scart-rgb-288p", "SCART RGB 720x288" },
            { "scart-rgb-288p-384", "SCART RGB 384x288" },
            { "jamma-240p", "JAMMA 720x240" },
            { "jamma-240p-native", "JAMMA 320x240" },
            { "jamma-240p-super", "JAMMA 1920x240" },
            { "jamma-288p", "JAMMA 720x288" },
            { "jamma-288p-native", "JAMMA 384x288" },
            { "jamma-288p-super", "JAMMA 1920x288" },
            { "jamma-480i", "JAMMA 720x480i" },
            { "jamma-480i-640", "JAMMA 640x480i" },
            { "jamma-576i", "JAMMA 720x576i" },
            { "jamma-576i-768", "JAMMA 768x576i" },
            { "jamma-25k", "JAMMA 25 kHz 496x384" },
            { "jamma-25k-512", "JAMMA 25 kHz 512x384" },
            { "jamma-31k", "JAMMA 31 kHz 640x480" },
            { "jamma-31k-480p", "JAMMA 31 kHz 720x480" },
            { "jamma-31k-576p", "JAMMA 31 kHz 720x576" },
        };
        const QStringList notPi5{ "scart-rgb-240p", "scart-rgb-240p-320", "scart-rgb-288p", "scart-rgb-288p-384",
                                  "jamma-480i", "jamma-480i-640", "jamma-576i", "jamma-576i-768" };
        const QStringList uncoded = uncodedPresets();
        QCOMPARE(int(uncoded.size()), 16);
        QStringList expected;
        for (const auto &[id, label] : all) {
            if (id.startsWith(QLatin1String("crt-gpio-")) ? !pi5() : pi5() && notPi5.contains(id))
                continue;
            if (board::isKeyboard() && (id == QLatin1String("crt-ntsc") || id == QLatin1String("crt-pal")))
                continue;
            expected << id + QLatin1Char('=') + label;
        }
        const auto offered = [this] {
            QStringList out;
            for (const QVariant &o : DisplayOutput(m_data.path()).options()) {
                const QVariantMap m = o.toMap();
                out << m.value("id").toString() + QLatin1Char('=') + m.value("label").toString();
            }
            return out;
        };
        QStringList coded;
        for (const QString &line : std::as_const(expected)) {
            if (!uncoded.contains(line.section(QLatin1Char('='), 0, 0)))
                coded << line;
        }
        qputenv("OSDOS_LAUNCHER_API", "14");
        QCOMPARE(offered(), coded);  // no socket
        StopHelper helper(this);
        qputenv("OSDOS_LAUNCHER_API", "13");
        QCOMPARE(offered(), coded);  // an osdos-stop that doesn't know their names
        qputenv("OSDOS_LAUNCHER_API", "14");
        QCOMPARE(offered(), expected);
    }

    // The chooser's first step: every output in a group with a line of its
    // own, each group's outputs together, and more than one group on a board.
    void groupedByKind() {
        inForce(QStringLiteral("hdmi"));
        qputenv("OSDOS_LAUNCHER_API", "14");
        StopHelper helper(this);
        QStringList groups;
        for (const QVariant &o : DisplayOutput(m_data.path()).options()) {
            const QVariantMap m = o.toMap();
            const QString group = m.value("group").toString();
            QVERIFY2(!group.isEmpty(), qPrintable(m.value("id").toString()));
            QVERIFY2(!m.value("groupHelp").toString().isEmpty(), qPrintable(group));
            if (groups.isEmpty() || groups.last() != group) {
                QVERIFY2(!groups.contains(group), qPrintable(group));
                groups << group;
            }
        }
        QStringList expected{ "HDMI", "Composite", "SCART RGB", "JAMMA 15 kHz", "JAMMA 25 kHz", "JAMMA 31 kHz" };
        if (board::isKeyboard() && !pi5())
            expected.removeAll(QStringLiteral("Composite"));
        QCOMPARE(groups, expected);
    }

    // The new presets' timings against the standards they are made from: the
    // clock, the pixels a line and the lines a frame give their line and
    // refresh rates, in the firmware's figures and the kernel's alike, and a
    // square-pixel mode's width is 4/3 of its height. HDMI's are VESA's by
    // their number, the same one for either port of a Pi 4.
    void timingsOfTheNewPresets() {
        struct Rate { const char *id; int width, height; double khz, hz; bool interlaced; };
        const Rate rates[] = {
            { "scart-rgb-480i-640", 640, 480, 15.734, 29.97, true },
            { "scart-rgb-576i-768", 768, 576, 15.625, 25, true },
            { "scart-rgb-240p-320", 320, 240, 15.734, 60.05, false },
            { "scart-rgb-288p-384", 384, 288, 15.625, 50.08, false },
            { "jamma-288p-native", 384, 288, 15.625, 50.08, false },
            { "jamma-576i-768", 768, 576, 15.625, 25, true },
            { "jamma-25k-512", 512, 384, 24.96, 60, false },
            { "jamma-31k-480p", 720, 480, 31.469, 59.94, false },
            { "jamma-31k-576p", 720, 576, 31.25, 50, false },
        };
        const auto text = [](const QString &id) {
            QFile f(QStringLiteral(PRESETS_DIR "/osdos-display-") + id + QStringLiteral(".txt"));
            return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
        };
        const auto near = [](double is, double wanted) { return qAbs(is - wanted) <= wanted * 0.001; };
        for (const Rate &r : rates) {
            const QString preset = text(QLatin1String(r.id));
            QRegularExpressionMatchIterator all = QRegularExpression(QStringLiteral(
                "^dpi_timings=(\\d+) \\d (\\d+) (\\d+) (\\d+) (\\d+) \\d (\\d+) (\\d+) (\\d+) 0 0 0 (\\d+) (\\d) (\\d+) 1$"),
                QRegularExpression::MultilineOption).globalMatch(preset);
            int firmware = 0;
            while (all.hasNext()) {
                const QRegularExpressionMatch m = all.next();
                const auto n = [&m](int i) { return m.captured(i).toInt(); };
                QCOMPARE(n(1), r.width);
                QCOMPARE(n(5), r.height);
                QCOMPARE(n(10), int(r.interlaced));
                const double line = double(n(11)) / (n(1) + n(2) + n(3) + n(4));
                // An interlaced frame's odd line is the firmware's own.
                const int lines = n(5) + n(6) + n(7) + n(8);
                QVERIFY2(near(line, r.khz * 1000), r.id);
                QVERIFY2(near(line / lines, r.hz), r.id);
                QCOMPARE(qRound(r.hz), n(9));
                ++firmware;
            }
            QCOMPARE(firmware, 2);  // the Pi 4's and the Pi 3's
            const QRegularExpressionMatch clock =
                QRegularExpression(QStringLiteral("clock-frequency=(\\d+)")).match(preset);
            const QRegularExpressionMatch h = QRegularExpression(
                QStringLiteral("dtparam=hactive=(\\d+),hfp=(\\d+),hsync=(\\d+),hbp=(\\d+)")).match(preset);
            const QRegularExpressionMatch v = QRegularExpression(
                QStringLiteral("dtparam=vactive=(\\d+),vfp=(\\d+),vsync=(\\d+),vbp=(\\d+)")).match(preset);
            QCOMPARE(clock.hasMatch(), preset.contains(QLatin1String("[pi5]")));
            if (clock.hasMatch()) {
                const auto sum = [](const QRegularExpressionMatch &m) {
                    return m.captured(1).toInt() + m.captured(2).toInt() + m.captured(3).toInt() + m.captured(4).toInt();
                };
                QCOMPARE(h.captured(1).toInt(), r.width);
                QCOMPARE(v.captured(1).toInt(), r.height);
                QVERIFY2(near(clock.captured(1).toDouble() / sum(h), r.khz * 1000), r.id);
                QVERIFY2(near(clock.captured(1).toDouble() / sum(h) / sum(v), r.hz), r.id);
                QCOMPARE(preset.contains(QLatin1String(",interlaced")), r.interlaced);
            }
            // The launcher's mode is the preset's own.
            if (preset.contains(QLatin1String("# osdos-mode: ")))
                QVERIFY2(preset.contains(QStringLiteral("# osdos-mode: %1x%2\n").arg(r.width).arg(r.height)), r.id);
        }
        const QList<QPair<const char *, int>> vesa{
            { "640x480@60", 4 }, { "800x600@60", 9 }, { "1024x768@60", 16 }, { "1152x864@75", 21 },
            { "1280x960@60", 32 }, { "1400x1050@60", 42 }, { "1600x1200@60", 51 },
        };
        for (const auto &[mode, number] : vesa) {
            const QString size = QString::fromLatin1(mode).section(QLatin1Char('@'), 0, 0);
            QCOMPARE(size.section(QLatin1Char('x'), 0, 0).toInt() * 3, size.section(QLatin1Char('x'), 1).toInt() * 4);
            const QString preset = text(QStringLiteral("hdmi-") + size);
            QVERIFY2(preset.contains(QStringLiteral("# osdos-mode: %1\n").arg(QLatin1String(mode))), mode);
            QVERIFY2(!preset.contains(QLatin1String("# osdos-output:")), mode);
            const QString set = QStringLiteral("hdmi_group=2\nhdmi_mode=%1\n").arg(number);
            QVERIFY2(preset.contains(QLatin1String("[pi4]\n") + set
                                     + QStringLiteral("hdmi_group:1=2\nhdmi_mode:1=%1\n").arg(number)), mode);
            QVERIFY2(preset.contains(QLatin1String("[pi3]\n") + set), mode);
        }
    }

    // Each preset offered exits with the code osdos-stop (scripts/install.sh)
    // writes it on: its place in DISPLAY_PRESETS, counted from the first of
    // the range util/ExitCodes.h names, none of them the one back, and
    // kDisplayThenPowerOff more to power off after it. Those without a code
    // are in the list past the range, by name alone.
    void exitCodesAreOsdosStops() {
        QFile script(QStringLiteral(INSTALL_SH));
        QVERIFY(script.open(QIODevice::ReadOnly));
        const QRegularExpressionMatch list = QRegularExpression(QStringLiteral("DISPLAY_PRESETS=\\(([^)]*)\\)"))
                                                 .match(QString::fromUtf8(script.readAll()));
        QVERIFY(list.hasMatch());
        const QStringList order = list.captured(1).split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        QCOMPARE(int(order.indexOf(QStringLiteral("previous"))),
                 exitcode::kDisplayRevert - exitcode::kDisplayPresetFirst);  // back to the output before
        qputenv("OSDOS_LAUNCHER_API", "9");
        inForce(QStringLiteral("hdmi"));
        const QStringList offered = ids(DisplayOutput(m_data.path()).options());
        QVERIFY(offered.contains(QStringLiteral("jamma-31k")));
        QCOMPARE(offered.contains(QStringLiteral("jamma-480i-640")), !pi5());
        const QStringList uncoded = uncodedPresets();
        for (const QString &id : uncoded)
            QVERIFY2(order.indexOf(id) > exitcode::kDisplayPresetLast - exitcode::kDisplayPresetFirst, qPrintable(id));
        QCOMPARE(int(order.size()), exitcode::kDisplayPresetLast - exitcode::kDisplayPresetFirst + 1 + int(uncoded.size()));
        for (const QString &id : offered) {
            QVERIFY2(!uncoded.contains(id), qPrintable(id));
            const int code = exitcode::kDisplayPresetFirst + int(order.indexOf(id));
            QVERIFY2(code >= exitcode::kDisplayPresetFirst && code <= exitcode::kDisplayPresetLast
                         && code != exitcode::kDisplayRevert,
                     qPrintable(id + QStringLiteral(" isn't osdos-stop's")));
            for (const bool off : { false, true }) {
                inForce(id == QLatin1String("hdmi") ? QStringLiteral("jamma-240p") : QStringLiteral("hdmi"));
                DisplayOutput output(m_data.path());
                QTest::ignoreMessage(QtInfoMsg, QRegularExpression(
                    QStringLiteral("-> %1%2: exit %3 for osdos-stop$")
                        .arg(QRegularExpression::escape(id), off ? QStringLiteral(", then off") : QString())
                        .arg(code + (off ? exitcode::kDisplayThenPowerOff : 0))));
                QVERIFY(off ? output.applyAndPowerOff(id) : output.apply(id));
            }
        }
    }
};

QTEST_GUILESS_MAIN(DisplayOutputTest)
#include "display_output_test.moc"
