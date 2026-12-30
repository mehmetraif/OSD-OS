// A video mode of a child's own through the hand-off of the screen
// (DisplayHandoff::setMode(), ScriptEntry::mode), as far as it goes without
// a screen: who may ask for one and when, what the hand-off says of a mode
// it doesn't set, and what a program is started with on its mode and
// without it. The DRM calls themselves (the mode set on a frame of its own
// size, the app's put back) need a Raspberry Pi's console: tests/README.md,
// "On a Raspberry Pi". And the screen held for what a launcher script left
// running, its process group polled less often once it lasts.
#include "modetest/GameMode.h"
#include "modules/scripts/ScriptLauncher.h"
#include "util/DisplayHandoff.h"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

class DisplayHandoffTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QByteArray m_display;

    // A Neo Geo game's mode on a 15 kHz arcade monitor.
    static modetest::ModeLine gameMode() {
        modetest::MonitorRange range;
        modetest::ModeLine mode;
        std::string why;
        if (!modetest::parseMonitorRange(modetest::kArcade15, &range, &why)
            || !modetest::modeFor(1920, 224, 59.185606, range, &mode, &why))
            qFatal("no mode: %s", why.c_str());
        return mode;
    }

    // A script that says what it was started with.
    QString script() {
        const QString path = m_dir.filePath(QStringLiteral("says.sh"));
        if (!QFileInfo::exists(path)) {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                qFatal("no script");
            file.write("#!/bin/sh\necho \"args=$*\"\necho \"keep=$OSDOS_TEST_KEEP\"\necho \"preload=$LD_PRELOAD\"\n");
            file.close();
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
        }
        return path;
    }

    ScriptEntry entry() {
        ScriptEntry e;
        e.path = script();
        e.basename = QStringLiteral("says.sh");
        e.meta.mode = QStringLiteral("takeover");
        e.argv = { QStringLiteral("as"), QStringLiteral("ever") };
        e.environment = { { QStringLiteral("OSDOS_TEST_KEEP"), QStringLiteral("no") } };
        e.modeArgv = { QStringLiteral("on"), QStringLiteral("its"), QStringLiteral("mode") };
        e.modeEnvironment = { { QStringLiteral("OSDOS_TEST_KEEP"), QStringLiteral("yes") },
                              { QStringLiteral("LD_PRELOAD"), QStringLiteral("libdl.so.2") } };
        return e;
    }

    // The run's own lines, without what anything else printed.
    static QString said(const ScriptLauncher &launcher, const char *key) {
        const QString start = QLatin1String(key) + QLatin1Char('=');
        for (const QString &line : launcher.outputText().split(QLatin1Char('\n'))) {
            if (line.startsWith(start))
                return line.mid(start.size());
        }
        return QStringLiteral("(not said)");
    }

private slots:
    // A hand-off as a desktop's: no console, so nothing of the VT or DRM,
    // and a takeover that isn't turned down for want of a screen to save.
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        m_display = qgetenv("DISPLAY");
        qputenv("DISPLAY", ":99");
        // A library the session preloads already, one every system has.
        qputenv("LD_PRELOAD", "libm.so.6");
    }
    void cleanupTestCase() {
        if (m_display.isEmpty())
            qunsetenv("DISPLAY");
        else
            qputenv("DISPLAY", m_display);
        qunsetenv("LD_PRELOAD");
    }

    // A mode is set only for the owner that holds the screen, and only where
    // a console's screen was handed over: never on a desktop.
    void aModeNeedsAConsoleHandedOver() {
        DisplayHandoff handoff;
        const modetest::ModeLine mode = gameMode();
        QString why;
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(
            "^\\[DisplayHandoff\\] arcade's mode 1920x224  15\\.684 kHz  59\\.19 Hz  39\\.132 MHz not set "
            "\\(the screen isn't handed over to it\\): it plays on the mode the screen is on$")));
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode, &why));
        QCOMPARE(why, QStringLiteral("the screen isn't handed over to it"));
        QVERIFY(!handoff.modeSet());

        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QVERIFY(!handoff.setMode(QStringLiteral("scripts"), mode, &why));
        QCOMPARE(why, QStringLiteral("the screen isn't handed over to it"));
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode, &why));
        QCOMPARE(why, QStringLiteral("no console's screen was handed over"));
        QVERIFY(!handoff.modeSet());
        handoff.releaseNow(QStringLiteral("arcade"));
        QVERIFY(!handoff.held());
    }

    // Tests have no screen: a stand-in answers for the kernel. The mode it
    // takes is the hand-off's until the screen is back; one it refuses
    // leaves none, with its reason.
    void aModeIsTheHandOffsUntilTheScreenIsBack() {
        // As on a console, where the hand-off would switch the VT and let go
        // of DRM: with the stand-in it touches neither.
        qunsetenv("DISPLAY");
        const auto desktop = qScopeGuard([] { qputenv("DISPLAY", ":99"); });
        DisplayHandoff handoff;
        const modetest::ModeLine mode = gameMode();
        QStringList asked;
        bool take = true;
        handoff.setModeSetter([&](const modetest::ModeLine &m, QString *why) {
            asked << QString::fromStdString(modetest::describe(m));
            if (!take)
                *why = QStringLiteral("the kernel refused it: Invalid argument");
            return take;
        });
        // Not before the screen is handed over, stand-in or not.
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode));
        QVERIFY(asked.isEmpty());

        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QTest::ignoreMessage(QtInfoMsg,
                             "[DisplayHandoff] arcade's mode set: 1920x224  15.684 kHz  59.19 Hz  39.132 MHz");
        QVERIFY(handoff.setMode(QStringLiteral("arcade"), mode));
        QVERIFY(handoff.modeSet());
        QCOMPARE(asked, QStringList({ QStringLiteral("1920x224  15.684 kHz  59.19 Hz  39.132 MHz") }));
        // One mode to a hand-off.
        QString why;
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode, &why));
        QCOMPARE(why, QStringLiteral("a mode is set for this hand-off already"));
        QCOMPARE(asked.size(), 1);
        QVERIFY(handoff.modeSet());
        handoff.releaseNow(QStringLiteral("arcade"));
        QVERIFY(!handoff.modeSet());

        // Refused: no mode, the reason passed on, and the next hand-off free
        // to ask again.
        take = false;
        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QTest::ignoreMessage(QtWarningMsg,
                             "[DisplayHandoff] arcade's mode 1920x224  15.684 kHz  59.19 Hz  39.132 MHz not set "
                             "(the kernel refused it: Invalid argument): it plays on the mode the screen is on");
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode, &why));
        QCOMPARE(why, QStringLiteral("the kernel refused it: Invalid argument"));
        QVERIFY(!handoff.modeSet());
        QCOMPARE(asked.size(), 2);
        handoff.releaseNow(QStringLiteral("arcade"));

        // The hand-back by the timer puts it back as well.
        take = true;
        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QVERIFY(handoff.setMode(QStringLiteral("arcade"), mode));
        bool back = false;
        handoff.releaseDeferred(QStringLiteral("arcade"), [&back] { back = true; }, 10);
        QTRY_VERIFY(back);
        QVERIFY(!handoff.modeSet());
        QVERIFY(!handoff.held());

        // A Raspberry Pi 4's output found to take its modes: as ever. Found
        // to keep its own: no mode is asked of it any more.
        QVERIFY(!handoff.modesIgnored());
        handoff.setModesTaken(true);
        QVERIFY(!handoff.modesIgnored());
        const qsizetype before = asked.size();
        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QVERIFY(handoff.setMode(QStringLiteral("arcade"), mode));
        QCOMPARE(asked.size(), before + 1);
        handoff.releaseNow(QStringLiteral("arcade"));
        handoff.setModesTaken(false);
        QVERIFY(handoff.modesIgnored());
        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QVERIFY(!handoff.setMode(QStringLiteral("arcade"), mode, &why));
        QCOMPARE(why, QStringLiteral("this Raspberry Pi's firmware keeps the display output's own"));
        QVERIFY(!handoff.modeSet());
        QCOMPARE(asked.size(), before + 1);
        handoff.releaseNow(QStringLiteral("arcade"));
    }

    // Something holds on to the screen as it is asked back (a child on its
    // way out): asked for again until it is the app's, which draws nothing
    // meanwhile. Not once it goes again to another; and lost, for a fresh
    // start to take, where it never comes.
    void aScreenHeldOnTo() {
        qunsetenv("DISPLAY");
        const auto desktop = qScopeGuard([] { qputenv("DISPLAY", ":99"); });
        DisplayHandoff handoff;
        handoff.setModeSetter([](const modetest::ModeLine &, QString *) { return true; });
        int asked = 0, freeAt = 3;
        handoff.setScreenTaker([&] { return ++asked >= freeAt; });
        QList<bool> drawing;
        handoff.setDrawingSwitch([&](bool draw) { drawing << draw; });
        QSignalSpy lost(&handoff, &DisplayHandoff::screenLost);

        QCOMPARE(handoff.acquire(QStringLiteral("player")), 0);
        bool over = false;
        handoff.releaseDeferred(QStringLiteral("player"), [&] { over = true; }, 0);
        QTRY_VERIFY(over);
        QVERIFY(!handoff.held());
        QCOMPARE(asked, 1);
        QCOMPARE(drawing, QList<bool>{ false });
        QTRY_COMPARE(drawing, (QList<bool>{ false, true }));
        QCOMPARE(asked, 3);
        QTest::qWait(600);
        QCOMPARE(asked, 3);

        freeAt = 1000;
        handoff.acquire(QStringLiteral("player"));
        handoff.releaseNow(QStringLiteral("player"));
        QTRY_VERIFY(asked >= 5);
        const int before = asked;
        QCOMPARE(handoff.acquire(QStringLiteral("arcade")), 0);
        QTest::qWait(600);
        QCOMPARE(asked, before);
        QCOMPARE(lost.size(), 0);

        handoff.releaseNow(QStringLiteral("arcade"));
        QTRY_COMPARE_WITH_TIMEOUT(lost.size(), 1, 12000);
        QTest::qWait(600);
        QCOMPARE(asked, before + 41);
        QCOMPARE(lost.size(), 1);
    }

    // A program started with a mode of its own: on it, with what keeps it
    // there (its other arguments, its variables over the rest, a library
    // preloaded after any the session preloads); where the mode wasn't set,
    // and for a run that asks for none, exactly as ever.
    void aRunOnItsOwnMode() {
        DisplayHandoff handoff;
        int asked = 0;
        bool take = true;
        handoff.setModeSetter([&](const modetest::ModeLine &, QString *why) {
            ++asked;
            if (!take)
                *why = QStringLiteral("the kernel refused it: Invalid argument");
            return take;
        });
        const auto run = [&](const ScriptEntry &e, ScriptLauncher &launcher) {
            QSignalSpy finished(&launcher, &ScriptLauncher::finished);
            QString error;
            if (!launcher.start(e, &error))
                return error;
            // While it runs the mode is the hand-off's, where it was set.
            const bool held = handoff.modeSet();
            if (!finished.wait(10000))
                return QStringLiteral("never finished");
            if (handoff.held() || handoff.modeSet())
                return QStringLiteral("the screen isn't back");
            return QStringLiteral("%1 %2").arg(finished.at(0).at(1).toString(), held ? "mode" : "no mode");
        };
        ScriptLauncher launcher(m_dir.path(), m_dir.path(), &handoff);
        launcher.setHandoffOwner(QStringLiteral("arcade"));

        // On its mode.
        ScriptEntry e = entry();
        e.mode = gameMode();
        QCOMPARE(run(e, launcher), QStringLiteral("ok mode"));
        QCOMPARE(asked, 1);
        QVERIFY(launcher.modeSet());
        QCOMPARE(said(launcher, "args"), QStringLiteral("on its mode"));
        QCOMPARE(said(launcher, "keep"), QStringLiteral("yes"));
        QCOMPARE(said(launcher, "preload"), QStringLiteral("libm.so.6:libdl.so.2"));

        // The mode refused: the run all the same, as one without a mode.
        take = false;
        QCOMPARE(run(e, launcher), QStringLiteral("ok no mode"));
        QCOMPARE(asked, 2);
        QVERIFY(!launcher.modeSet());
        QCOMPARE(said(launcher, "args"), QStringLiteral("as ever"));
        QCOMPARE(said(launcher, "keep"), QStringLiteral("no"));
        QCOMPARE(said(launcher, "preload"), QStringLiteral("libm.so.6"));

        // A run that asks for none: the screen is never asked.
        take = true;
        e.mode.reset();
        QCOMPARE(run(e, launcher), QStringLiteral("ok no mode"));
        QCOMPARE(asked, 2);
        QCOMPARE(said(launcher, "args"), QStringLiteral("as ever"));
        QCOMPARE(said(launcher, "preload"), QStringLiteral("libm.so.6"));

        // Nor for one that keeps to the app's own screen (console).
        e = entry();
        e.mode = gameMode();
        e.meta.mode = QStringLiteral("console");
        QCOMPARE(run(e, launcher), QStringLiteral("ok no mode"));
        QCOMPARE(asked, 2);
        QCOMPARE(said(launcher, "args"), QStringLiteral("as ever"));

        // And with no hand-off at all to ask.
        ScriptLauncher alone(m_dir.path(), m_dir.path(), nullptr);
        e.meta.mode = QStringLiteral("takeover");
        QSignalSpy finished(&alone, &ScriptLauncher::finished);
        QString error;
        QVERIFY2(alone.start(e, &error), qPrintable(error));
        QVERIFY(finished.wait(10000));
        QVERIFY(!alone.modeSet());
        QCOMPARE(said(alone, "args"), QStringLiteral("as ever"));

        // A library its own environment preloads (a recomp game's keeping
        // the screen's mode on any): after the session's, and once though
        // its mode asks for it again.
        e = entry();
        e.environment << qMakePair(QStringLiteral("LD_PRELOAD"), QStringLiteral("libdl.so.2"));
        QCOMPARE(run(e, launcher), QStringLiteral("ok no mode"));
        QCOMPARE(said(launcher, "preload"), QStringLiteral("libm.so.6:libdl.so.2"));
        e.mode = gameMode();
        QCOMPARE(run(e, launcher), QStringLiteral("ok mode"));
        QCOMPARE(said(launcher, "args"), QStringLiteral("on its mode"));
        QCOMPARE(said(launcher, "preload"), QStringLiteral("libm.so.6:libdl.so.2"));
    }

    // A run on the screen's own mode with other columns: the mode the screen
    // is on in everything else, and the run as on any mode of its own.
    void aRunOnOtherColumns() {
        modetest::ModeLine screen;
        std::string why;
        QVERIFY2(modetest::parseModeLine("1920x288 39.0 1920 1992 2176 2496 288 291 294 312 -hsync -vsync", &screen, &why),
                 why.c_str());
        qunsetenv("DISPLAY");
        const auto desktop = qScopeGuard([] { qputenv("DISPLAY", ":99"); });
        DisplayHandoff handoff;
        QStringList asked;
        bool take = true;
        handoff.setModeSetter([&](const modetest::ModeLine &m, QString *reason) {
            asked << QString::fromStdString(modetest::describe(m));
            if (!take)
                *reason = QStringLiteral("the kernel refused it: Invalid argument");
            return take;
        }, screen);
        ScriptLauncher launcher(m_dir.path(), m_dir.path(), &handoff);
        launcher.setHandoffOwner(QStringLiteral("arcade"));
        ScriptEntry e = entry();
        e.modeColumns = 384;
        QSignalSpy finished(&launcher, &ScriptLauncher::finished);
        QString error;
        QTest::ignoreMessage(QtInfoMsg,
                             "[DisplayHandoff] arcade's mode set: 384x288  15.625 kHz  50.08 Hz  7.797 MHz");
        QVERIFY2(launcher.start(e, &error), qPrintable(error));
        QVERIFY(handoff.modeSet());
        QVERIFY(finished.wait(10000));
        QCOMPARE(asked, QStringList({ QStringLiteral("384x288  15.625 kHz  50.08 Hz  7.797 MHz") }));
        QVERIFY(launcher.modeSet());
        QCOMPARE(said(launcher, "args"), QStringLiteral("on its mode"));
        QCOMPARE(said(launcher, "keep"), QStringLiteral("yes"));
        QTRY_VERIFY(!handoff.held());

        // Refused: as one without.
        take = false;
        finished.clear();
        QTest::ignoreMessage(QtWarningMsg,
                             "[DisplayHandoff] arcade's mode 384 pixels across not set (the kernel refused it: "
                             "Invalid argument): it plays on the mode the screen is on");
        QVERIFY2(launcher.start(e, &error), qPrintable(error));
        QVERIFY(finished.wait(10000));
        QVERIFY(!launcher.modeSet());
        QCOMPARE(said(launcher, "args"), QStringLiteral("as ever"));
        QTRY_VERIFY(!handoff.held());
    }

    // A console's keys reach the app as well as the program that has the
    // screen: Ctrl+Q is a script's or a game's own there, and still the
    // app's over a video's mpv, on a desktop, and once the screen is back.
    void aProgramHasItsKeysOnAConsole() {
        DisplayHandoff handoff;
        QVERIFY(!handoff.programHasKeys());
        QCOMPARE(handoff.acquire(QStringLiteral("scripts")), 0);
        QVERIFY(!handoff.programHasKeys());
        handoff.releaseNow(QStringLiteral("scripts"));

        qunsetenv("DISPLAY");
        const auto desktop = qScopeGuard([] { qputenv("DISPLAY", ":99"); });
        handoff.setModeSetter([](const modetest::ModeLine &, QString *) { return true; });
        for (const QString &owner : { QStringLiteral("scripts"), QStringLiteral("arcade") }) {
            QCOMPARE(handoff.acquire(owner), 0);
            QVERIFY(handoff.programHasKeys());
            handoff.releaseNow(owner);
            QVERIFY(!handoff.programHasKeys());
        }
        QCOMPARE(handoff.acquire(QStringLiteral("mpv")), 0);
        QVERIFY(handoff.held());
        QVERIFY(!handoff.programHasKeys());
        handoff.releaseNow(QStringLiteral("mpv"));
    }

    // How a script ended, as its view says it: the exit code, the signal
    // that ended one that crashed or was killed, not an "EXIT 9"; and an
    // executable text without a #! line runs, by /bin/sh, as it does typed
    // in a shell, rather than fail to start.
    void howAScriptEnded_data() {
        QTest::addColumn<QByteArray>("text");
        QTest::addColumn<QString>("reason");
        QTest::addColumn<QString>("ending");
        QTest::addColumn<QString>("output");
        QTest::newRow("done") << QByteArray("#!/bin/sh\necho hello\n") << "ok" << "EXIT 0" << "hello";
        QTest::newRow("exit code") << QByteArray("#!/bin/sh\nexit 9\n") << "failed" << "EXIT 9" << "";
        QTest::newRow("signal") << QByteArray("#!/bin/sh\nkill -9 $$\n") << "failed" << "KILLED BY SIGNAL 9" << "";
        QTest::newRow("no #! line") << QByteArray("# Says hello.\necho \"hello from $0\" | sed 's,/.*/,,'\n")
                                    << "ok" << "EXIT 0" << "hello from ends.sh";
        QTest::newRow("empty") << QByteArray() << "ok" << "EXIT 0" << "";
        QTest::newRow("no such interpreter") << QByteArray("#!/no/such/program\n") << "failed_to_start" << "FAILED TO START"
                                             << "[OSD/OS] Failed to start";
    }
    void howAScriptEnded() {
        QFETCH(QByteArray, text);
        QFETCH(QString, reason);
        QFETCH(QString, ending);
        QFETCH(QString, output);
        const QString path = m_dir.filePath(QStringLiteral("ends.sh"));
        QFile::remove(path);
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(text);
        file.close();
        QVERIFY(file.setPermissions(file.permissions() | QFileDevice::ExeOwner));
        ScriptEntry e;
        e.basename = QStringLiteral("ends.sh");
        e.path = path;
        ScriptLauncher launcher(m_dir.path(), m_dir.path(), nullptr);
        QCOMPARE(launcher.ending(), QString());
        QSignalSpy finished(&launcher, &ScriptLauncher::finished);
        QString error;
        QVERIFY2(launcher.start(e, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QCOMPARE(finished.first().at(1).toString(), reason);
        QCOMPARE(launcher.ending(), ending);
        const QString said = launcher.outputText().trimmed();
        QCOMPARE(output.isEmpty() ? said : said.left(output.size()), output);
    }

    // The lines of the run before go as the next one starts, and whoever
    // shows them is told: this one may say nothing for as long as it lasts.
    // A long output is told of less often than a short one, each time laid
    // out whole.
    void aRunStartsWithNoOutput() {
        const auto script = [this](const char *name, const QByteArray &text) {
            QFile file(m_dir.filePath(QLatin1String(name)));
            if (!file.open(QIODevice::WriteOnly))
                qFatal("no script");
            file.write(text);
            file.close();
            ScriptEntry e;
            e.basename = QLatin1String(name);
            e.path = file.fileName();
            return e;
        };
        ScriptLauncher launcher(m_dir.path(), m_dir.path(), nullptr);
        QSignalSpy finished(&launcher, &ScriptLauncher::finished);
        QString shown;
        int times = 0;
        connect(&launcher, &ScriptLauncher::outputChanged, this, [&] {
            shown = launcher.outputText();
            ++times;
        });
        // Something every 20 ms for a second and a half, 16 KB of it first.
        QVERIFY(launcher.start(script("chatty.sh", "head -c 16000 /dev/zero | tr '\\0' x | fold -w 79; echo\n"
                                                   "for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25\n"
                                                   "do echo line $i; sleep 0.06; done\n"), nullptr));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 10000);
        QVERIFY(shown.endsWith(QLatin1String("line 25")));
        QVERIFY2(times <= 8, qPrintable(QString::number(times)));

        QVERIFY(launcher.start(script("quiet.sh", "sleep 0.5\n"), nullptr));
        QCOMPARE(shown, QString());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
        QCOMPARE(shown, QString());
    }

    // A launcher script that starts its program in the background and exits:
    // the screen is held until the program ends too, the group polled four
    // times a second at first, and once a second when it has outlived
    // kGroupWarnMs (a session, which may last hours: each poll reads /proc).
    // The screen comes back once it ends, and the next run's drain is polled
    // fast again.
    void aLauncherScriptsGroupIsPolledLessOnceItLasts() {
        DisplayHandoff handoff;
        ScriptLauncher launcher(m_dir.path(), m_dir.path(), &handoff);
        // The drain's timer: the launcher's one timer that repeats.
        QTimer *poll = nullptr;
        for (QTimer *timer : launcher.findChildren<QTimer *>()) {
            if (!timer->isSingleShot())
                poll = timer;
        }
        QVERIFY(poll);
        const auto launcherScript = [this](const char *name, int seconds) {
            const QString path = m_dir.filePath(QLatin1String(name));
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly))
                return QString();
            file.write(QByteArray("#!/bin/sh\nsleep ") + QByteArray::number(seconds) + " &\nexit 0\n");
            file.close();
            file.setPermissions(file.permissions() | QFileDevice::ExeOwner);
            return path;
        };
        ScriptEntry e;
        e.basename = QStringLiteral("launcher.sh");
        e.path = launcherScript("launcher.sh", 7);
        e.meta.mode = QStringLiteral("takeover");
        QSignalSpy finished(&launcher, &ScriptLauncher::finished);
        QString error;
        QVERIFY2(launcher.start(e, &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(launcher.drainingGroup(), 5000);
        QCOMPARE(poll->interval(), 250);
        QTRY_COMPARE_WITH_TIMEOUT(poll->interval(), 1000, 6500);
        QVERIFY(launcher.drainingGroup());
        QVERIFY(handoff.held());
        QVERIFY(finished.isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
        QVERIFY(!launcher.drainingGroup());
        QVERIFY(!handoff.held());

        e.basename = QStringLiteral("brief.sh");
        e.path = launcherScript("brief.sh", 1);
        QVERIFY2(launcher.start(e, &error), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(launcher.drainingGroup(), 5000);
        QCOMPARE(poll->interval(), 250);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 5000);
    }
};

QTEST_GUILESS_MAIN(DisplayHandoffTest)
#include "display_handoff_test.moc"
