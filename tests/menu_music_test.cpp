// The menu music (MenuMusic) against a stand-in for mpv: a shell script first
// on PATH that writes down when it starts and what, and stays until killed
// (or, told to fail, ends at once, as mpv does on a file it can't play, and
// with no sound card to play through). And stand-ins for FluidSynth and
// openmpt123, which write down what they were asked to make and make a file
// of it, and for ALSA's list of sound cards (OSDOS_ASOUND_DIR).
#include "audio/BackgroundMpv.h"
#include "audio/MenuMusic.h"
#include "modules/ambient_mode/AmbientModeBackend.h"
#include "modules/weather/WeatherBackend.h"
#include "util/MpvSocket.h"
#include "util/RuntimeFiles.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

// The menu music playing with its stand-in's starts on record. QProcess says a
// process runs before the stand-in, a shell script, has written its "start"
// line, so a test that waited for playing() alone and then held the music
// off, or counted the starts at once, ran ahead of the script on a slow
// machine: the script was ended before its line, or the count came one short.
#define TRY_PLAYING_ON_RECORD(count, timeout) \
    do { \
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), timeout); \
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), count, timeout); \
    } while (false)

static const char kStandIn[] = R"(#!/bin/sh
log="$FAKE_MPV_LOG"
media=""
for a in "$@"; do
  case "$a" in --input-ipc-server=*) echo "socket ${a#--input-ipc-server=}" >> "$log" ;; esac
  media="$a"
done
echo "start $(basename "$media") $$" >> "$log"
if [ "$FAKE_MPV_MODE" = fail ]; then exit 2; fi
if [ "$FAKE_MPV_MODE" = stubborn ]; then trap '' TERM; fi
if [ "$FAKE_MPV_MODE" = card ] && ! grep -q '^ *[0-9]' "$OSDOS_ASOUND_DIR/cards"; then exit 2; fi
case "$media" in *.xm) if [ "$FAKE_MPV_MODULE" = fail ]; then exit 2; fi ;; esac
i=0
while [ $i -lt 600 ]; do
  sleep 0.05; i=$((i+1))
  if [ "$FAKE_MPV_MODE" = card ] && ! grep -q '^ *[0-9]' "$OSDOS_ASOUND_DIR/cards"; then exit 2; fi
done
)";

// FluidSynth's (-F file) and openmpt123's (-o file) stand-in: the file it
// writes follows OUT_FLAG.
static QByteArray renderer(const char *name, const char *outFlag) {
    return QByteArray(R"(#!/bin/sh
out=""
prev=""
for a in "$@"; do
  if [ "$prev" = ")") + outFlag + R"(" ]; then out="$a"; fi
  prev="$a"
done
echo "render )" + name + R"( $*" >> "$FAKE_MPV_LOG"
if [ -n "$FAKE_RENDER_DELAY" ]; then sleep "$FAKE_RENDER_DELAY"; fi
if [ "$FAKE_RENDER_MODE" = fail ]; then exit 1; fi
printf 'RIFF0000WAVEfmt ' > "$out"
)";
}

class MenuMusicTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_log;
    QString m_tune;
    MenuMusic *m_music = nullptr;

    QStringList logged(const QString &what) const {
        QFile f(m_log);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        return lines.filter(QRegularExpression(QLatin1Char('^') + what));
    }
    QStringList starts() const { return logged(QStringLiteral("start ")); }
    QStringList renders() const { return logged(QStringLiteral("render ")); }
    // The control sockets mpv was given, in the order it was started.
    QStringList sockets() const {
        QStringList paths;
        for (const QString &line : logged(QStringLiteral("socket ")))
            paths << line.mid(7);
        return paths;
    }
    static bool writeFile(const QString &path, const QByteArray &data) {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    }
    static bool writeScript(const QString &path, const QByteArray &script) {
        QFile f(path);
        return writeFile(path, script)
            && f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    QString cache() const { return m_dir.path() + QStringLiteral("/cache"); }
    // ALSA's list of cards, as /proc/asound has it: a USB sound card that
    // can play, or none.
    bool soundCard(bool there) const {
        const QString asound = m_dir.path() + QStringLiteral("/asound");
        return QDir().mkpath(asound + QStringLiteral("/card1/pcm0p"))
            && writeFile(asound + QStringLiteral("/cards"),
                         there ? QByteArray(" 1 [Device         ]: USB-Audio - USB Audio Device\n"
                                            "                      USB Audio Device at usb-xhci-hcd.0-1, full speed\n")
                               : QByteArray("--- no soundcards ---\n"));
    }
    // What the cache holds of the menu music's.
    QStringList made() const {
        QStringList files;
        QDirIterator it(cache(), { QStringLiteral("*.wav") }, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            files << QFileInfo(it.next()).fileName();
        return files;
    }
    // Whether the last stand-in started is still there.
    bool lastAlive() const {
        const QStringList all = starts();
        if (all.isEmpty())
            return false;
        const QString pid = all.last().section(QLatin1Char(' '), 2, 2);
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        return stat.open(QIODevice::ReadOnly) && !QString::fromLatin1(stat.readAll()).contains(QStringLiteral(") Z "));
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        const QString bin = m_dir.path() + QStringLiteral("/bin");
        QVERIFY(QDir().mkpath(bin));
        QVERIFY(writeScript(bin + QStringLiteral("/mpv"), kStandIn));
        QVERIFY(writeScript(bin + QStringLiteral("/fluidsynth"), renderer("fluidsynth", "-F")));
        QVERIFY(writeScript(bin + QStringLiteral("/openmpt123"), renderer("openmpt123", "-o")));
        qputenv("PATH", bin.toUtf8() + ':' + qgetenv("PATH"));
        qputenv("TMPDIR", m_dir.path().toUtf8());
        qputenv("XDG_CACHE_HOME", cache().toUtf8());
        // The sound cards are the test's own, whatever the machine has, with
        // no sound server to pick one in ALSA's place.
        qputenv("OSDOS_ASOUND_DIR", (m_dir.path() + QStringLiteral("/asound")).toUtf8());
        qputenv("XDG_RUNTIME_DIR", m_dir.path().toUtf8());
        qunsetenv("PULSE_SERVER");
        m_log = m_dir.path() + QStringLiteral("/mpv.log");
        qputenv("FAKE_MPV_LOG", m_log.toUtf8());
        m_tune = m_dir.path() + QStringLiteral("/tune.ogg");
        QFile tune(m_tune);
        QVERIFY(tune.open(QIODevice::WriteOnly));
    }

    void init() {
        QFile::remove(m_log);
        QDir(cache()).removeRecursively();
        qputenv("FAKE_MPV_MODE", "play");
        qputenv("FAKE_MPV_MODULE", "play");
        qputenv("FAKE_RENDER_MODE", "make");
        qputenv("FAKE_RENDER_DELAY", "");
        QVERIFY(soundCard(true));
        m_music = new MenuMusic(m_dir.path() + QStringLiteral("/data"));
    }

    void cleanup() {
        delete m_music;
        m_music = nullptr;
    }

    // Wanted, with a tune: it plays, a moment later.
    void playsWhenWanted() {
        m_music->setSource(QUrl::fromLocalFile(m_tune).toString());
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QVERIFY(starts().first().startsWith(QStringLiteral("start tune.ogg")));
        QVERIFY(m_music->playing());
        m_music->setWanted(false);
        QVERIFY(!m_music->playing());
        QTRY_VERIFY_WITH_TIMEOUT(!lastAlive(), 1000);
    }

    // Something about to play sound holds it off: gone by the time hold()
    // returns, so the sound card is free; back once released.
    void holdStopsAtOnce() {
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        TRY_PLAYING_ON_RECORD(1, 3000);
        QElapsedTimer held;
        held.start();
        MenuMusic::hold(QStringLiteral("video"));
        QVERIFY(held.elapsed() < 350);
        QVERIFY(!m_music->playing());
        QVERIFY(!lastAlive());
        // Held, it stays quiet however long.
        QTest::qWait(1200);
        QCOMPARE(starts().size(), 1);
        MenuMusic::release(QStringLiteral("video"));
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QVERIFY(m_music->playing());
    }

    // A hold and its release in quick turns don't start it in between, and
    // two holders keep it off until both let go.
    void holdsAddUp() {
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        TRY_PLAYING_ON_RECORD(1, 3000);
        MenuMusic::hold(QStringLiteral("a"));
        MenuMusic::hold(QStringLiteral("b"));
        MenuMusic::release(QStringLiteral("a"));
        QTest::qWait(1200);
        QVERIFY(!m_music->playing());
        QCOMPARE(starts().size(), 1);
        MenuMusic::release(QStringLiteral("b"));
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), 3000);
    }

    // A file mpv can't play isn't tried again and again.
    void failedFileNotRetried() {
        qputenv("FAKE_MPV_MODE", "fail");
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_music->playing(), 2000);
        MenuMusic::hold(QStringLiteral("x"));
        MenuMusic::release(QStringLiteral("x"));
        QTest::qWait(1500);
        QCOMPARE(starts().size(), 1);
        // Another source is tried.
        qputenv("FAKE_MPV_MODE", "play");
        m_music->setSource(m_dir.path() + QStringLiteral("/bin/../tune.ogg"));
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
    }

    // No sound card to play through (a USB card unplugged, or not up yet as
    // the Pi starts): mpv ends at once, as on a file it can't play, but the
    // file isn't given up on, nor started over and over; it plays once a
    // card is there.
    void waitsForASoundCard() {
        QVERIFY(soundCard(false));
        qputenv("FAKE_MPV_MODE", "card");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(
                                               "^\\[MenuMusic\\] no sound card to play .*/tune\\.ogg through")));
        QTest::failOnWarning(QRegularExpression(QStringLiteral("couldn't play")));
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(!m_music->playing(), 2000);
        QTest::qWait(2500);
        QCOMPARE(starts().size(), 1);
        QVERIFY(soundCard(true));
        TRY_PLAYING_ON_RECORD(2, 5000);
    }

    // The card gone while the tune has long played (a USB card pulled out):
    // mpv ends, and the tune plays again once a card is back.
    void cardGoneWhilePlaying() {
        qputenv("FAKE_MPV_MODE", "card");
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(
                                               "^\\[MenuMusic\\] no sound card to play .*/tune\\.ogg through")));
        QTest::failOnWarning(QRegularExpression(QStringLiteral("couldn't play")));
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        TRY_PLAYING_ON_RECORD(1, 3000);
        QTest::qWait(3200);
        QVERIFY(soundCard(false));
        QTRY_VERIFY_WITH_TIMEOUT(!m_music->playing(), 2000);
        QTest::qWait(2500);
        QCOMPARE(starts().size(), 1);
        QVERIFY(soundCard(true));
        TRY_PLAYING_ON_RECORD(2, 5000);
    }

    // A tune given up on is tried once more on another sound card (Settings →
    // Sound → Audio Output): the card before may be what couldn't play it.
    void anotherCardTriesAgain() {
        qputenv("FAKE_MPV_MODE", "fail");
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(m_music->findChildren<QProcess *>().isEmpty(), 3000);
        qputenv("FAKE_MPV_MODE", "play");
        m_music->restart();
        TRY_PLAYING_ON_RECORD(2, 3000);
    }

    // A MIDI file: FluidSynth makes it into a WAV with the SoundFont beside
    // it, and mpv plays that; the next time, the WAV made then.
    void midiMadeIntoWav() {
        const QString midi = m_dir.path() + QStringLiteral("/song.mid");
        QVERIFY(writeFile(midi, "MThd"));
        QVERIFY(writeFile(m_dir.path() + QStringLiteral("/song.sf2"), "sfbk"));
        m_music->setSource(midi);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QCOMPARE(renders().size(), 1);
        QVERIFY(renders().first().startsWith(QStringLiteral("render fluidsynth ")));
        QVERIFY(renders().first().contains(QStringLiteral("/song.sf2 ")));
        QVERIFY(renders().first().endsWith(QStringLiteral("/song.mid")));
        QVERIFY(starts().first().contains(QStringLiteral(".wav ")));
        QCOMPARE(made().size(), 1);
        m_music->setWanted(false);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QCOMPARE(renders().size(), 1);
    }

    // What can't play here says why, for Music File's help line: a MIDI
    // file without FluidSynth; nothing for one that can, or a recording.
    void missingFor() {
        const QString midi = m_dir.path() + QStringLiteral("/said.mid");
        QVERIFY(writeFile(midi, "MThd"));
        QVERIFY(writeFile(m_dir.path() + QStringLiteral("/said.sf2"), "sfbk"));
        QCOMPARE(m_music->missingFor(midi), QString());
        QCOMPARE(m_music->missingFor(m_tune), QString());
        QCOMPARE(m_music->missingFor(QString()), QString());
        const QByteArray path = qgetenv("PATH");
        const QString none = m_dir.path() + QStringLiteral("/nothing");
        QVERIFY(QDir().mkpath(none));
        qputenv("PATH", none.toUtf8());
        const QString why = m_music->missingFor(midi);
        qputenv("PATH", path);
        QVERIFY2(why.contains(QStringLiteral("FluidSynth")), qPrintable(why));
        QCOMPARE(m_music->missingFor(m_tune), QString());
    }

    // No SoundFont beside it: the first in the data folder's soundfonts.
    void dataFolderSoundFont() {
        const QString fonts = m_dir.path() + QStringLiteral("/data/soundfonts");
        QVERIFY(QDir().mkpath(fonts));
        QVERIFY(writeFile(fonts + QStringLiteral("/b.sf2"), "sfbk"));
        QVERIFY(writeFile(fonts + QStringLiteral("/a.sf2"), "sfbk"));
        const QString midi = m_dir.path() + QStringLiteral("/lone.mid");
        QVERIFY(writeFile(midi, "MThd"));
        m_music->setSource(midi);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QVERIFY(renders().first().contains(QStringLiteral("/soundfonts/a.sf2 ")));
    }

    // FluidSynth failing (a moment after it starts): nothing played, and not
    // tried again until the source changes.
    void renderFails() {
        qputenv("FAKE_RENDER_MODE", "fail");
        qputenv("FAKE_RENDER_DELAY", "0.3");
        const QString midi = m_dir.path() + QStringLiteral("/bad.mid");
        QVERIFY(writeFile(midi, "MThd"));
        QVERIFY(writeFile(m_dir.path() + QStringLiteral("/bad.sf2"), "sfbk"));
        m_music->setSource(midi);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(renders().size(), 1, 3000);
        // Its failure taken in (the process gone) first: held while it still
        // ran, it would be stopped, not failed, and made again on release.
        QTRY_VERIFY_WITH_TIMEOUT(m_music->findChildren<QProcess *>().isEmpty(), 3000);
        MenuMusic::hold(QStringLiteral("x"));
        MenuMusic::release(QStringLiteral("x"));
        QTest::qWait(1500);
        QCOMPARE(renders().size(), 1);
        QVERIFY(starts().isEmpty());
        QVERIFY(made().isEmpty());
    }

    // Held while FluidSynth works: it is stopped, nothing half made is kept,
    // and it is made again once nothing holds the music.
    void holdStopsRendering() {
        qputenv("FAKE_RENDER_DELAY", "1");
        const QString midi = m_dir.path() + QStringLiteral("/slow.mid");
        QVERIFY(writeFile(midi, "MThd"));
        QVERIFY(writeFile(m_dir.path() + QStringLiteral("/slow.sf2"), "sfbk"));
        m_music->setSource(midi);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(renders().size(), 1, 3000);
        MenuMusic::hold(QStringLiteral("video"));
        QTest::qWait(1500);
        QVERIFY(starts().isEmpty());
        QVERIFY(made().isEmpty());
        MenuMusic::release(QStringLiteral("video"));
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 5000);
        QCOMPARE(renders().size(), 2);
    }

    // A tracker's module plays as it is; one mpv can't play, openmpt123
    // makes into a WAV for it.
    void modules() {
        const QString xm = m_dir.path() + QStringLiteral("/tune.xm");
        QVERIFY(writeFile(xm, "Extended Module: "));
        m_music->setSource(xm);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QVERIFY(starts().first().startsWith(QStringLiteral("start tune.xm ")));
        QVERIFY(renders().isEmpty());

        qputenv("FAKE_MPV_MODULE", "fail");
        const QString other = m_dir.path() + QStringLiteral("/other.xm");
        QVERIFY(writeFile(other, "Extended Module: "));
        m_music->setSource(other);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 3, 5000);
        QVERIFY(starts().at(1).startsWith(QStringLiteral("start other.xm ")));
        QCOMPARE(renders().size(), 1);
        QVERIFY(renders().first().startsWith(QStringLiteral("render openmpt123 ")));
        QVERIFY(renders().first().endsWith(QStringLiteral("-- ") + other));
        QVERIFY(starts().at(2).contains(QStringLiteral(".wav ")));
        QVERIFY(m_music->playing());
    }

    // A name with a ? or a # in it, which a URL would take for its query or
    // fragment, and a %: played as it is, given as a path or as a URL.
    void oddNames() {
        const QString odd = m_dir.path() + QStringLiteral("/why?#1%25.ogg");
        QVERIFY(writeFile(odd, "OggS"));
        m_music->setSource(odd);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 3000);
        QVERIFY(starts().at(0).startsWith(QStringLiteral("start why?#1%25.ogg ")));
        m_music->setSource(QUrl::fromLocalFile(odd).toString());
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QVERIFY(starts().at(1).startsWith(QStringLiteral("start why?#1%25.ogg ")));
    }

    // An mpv that can't even be started (FailedToStart, no finished()): said
    // once, nothing of it left behind, and not tried again until the source
    // changes.
    void unstartable() {
        const QString mpv = m_dir.path() + QStringLiteral("/bin/mpv");
        QVERIFY(writeScript(mpv, "#!/nonexistent/sh\n"));
        const auto restore = qScopeGuard([mpv] { writeScript(mpv, kStandIn); });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("^\\[MenuMusic\\] mpv couldn't play .*/tune\\.ogg")));
        QTest::failOnWarning(QRegularExpression(QStringLiteral("couldn't play")));
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTest::qWait(1500);
        QVERIFY(!m_music->playing());
        MenuMusic::hold(QStringLiteral("x"));
        MenuMusic::release(QStringLiteral("x"));
        QTest::qWait(1500);
        QVERIFY(!m_music->playing());
        QTRY_VERIFY_WITH_TIMEOUT(m_music->findChildren<QProcess *>().isEmpty(), 1000);
    }

    // No file there (on a USB drive not mounted yet as the Pi starts):
    // nothing started, said once, and played once it is there.
    void missingFile() {
        const QString gone = m_dir.path() + QStringLiteral("/gone.ogg");
        QFile::remove(gone);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("^\\[MenuMusic\\] .*/gone\\.ogg: no such file")));
        QTest::failOnWarning(QRegularExpression(QStringLiteral("no such file")));
        // Looked for every three seconds, more often here.
        QCOMPARE(m_music->m_fileWait.interval(), 3000);
        m_music->m_fileWait.setInterval(200);
        m_music->setSource(gone);
        m_music->setWanted(true);
        QTest::qWait(1500);
        QVERIFY(starts().isEmpty());
        QVERIFY(writeFile(gone, "OggS"));
        TRY_PLAYING_ON_RECORD(1, 5000);
        // Not looked for while something holds the music off.
        QFile::remove(gone);
        MenuMusic::hold(QStringLiteral("x"));
        QVERIFY(!m_music->playing());
        QVERIFY(writeFile(gone, "OggS"));
        QTest::qWait(1000);
        QCOMPARE(starts().size(), 1);
        MenuMusic::release(QStringLiteral("x"));
        TRY_PLAYING_ON_RECORD(2, 3000);
        QFile::remove(gone);
    }

    // The app killed, or crashed, with a tune playing: mpv ends with it
    // (util/TiedProcess.h). The app is a second run of this test, which plays
    // and waits (main()).
    void endsWithTheApp() {
        QProcess app;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("OSDOS_TEST_PLAYS"), m_tune);
        app.setProcessEnvironment(env);
        app.start(QCoreApplication::applicationFilePath(), QStringList());
        QVERIFY(app.waitForStarted(3000));
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 1, 10000);
        QVERIFY(lastAlive());
        app.kill();
        QVERIFY(app.waitForFinished(3000));
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
        QTRY_VERIFY_WITH_TIMEOUT(!lastAlive(), 3000);
#endif
    }

    // One left playing all the same (macOS and OpenBSD say nothing of a
    // parent's end) is told to quit as OSD/OS starts, by the socket it left;
    // that of an OSD/OS that runs is left alone.
    void leftOverEnded() {
        QProcess gone;
        gone.start(QStringLiteral("true"), QStringList());
        QVERIFY(gone.waitForStarted(3000));
        const qint64 pid = gone.processId();
        QVERIFY(gone.waitForFinished(3000));
        const QString left = runtimefiles::path(QStringLiteral("osdos-menu-music-%1.sock").arg(pid));
        QProcess other;
        other.start(QStringLiteral("sleep"), { QStringLiteral("30") });
        QVERIFY(other.waitForStarted(3000));
        const QString runs = runtimefiles::path(QStringLiteral("osdos-menu-music-%1.sock").arg(other.processId()));
        QLocalServer mpv, another;
        QVERIFY(mpv.listen(left));
        QVERIFY(another.listen(runs));
        delete m_music;
        m_music = new MenuMusic(m_dir.path() + QStringLiteral("/data"));
        QTRY_VERIFY_WITH_TIMEOUT(mpv.hasPendingConnections(), 3000);
        QLocalSocket *ipc = mpv.nextPendingConnection();
        QTRY_COMPARE_WITH_TIMEOUT(ipc->bytesAvailable(), 21, 3000);
        QCOMPARE(ipc->readAll(), QByteArray("{\"command\":[\"quit\"]}\n"));
        QVERIFY(!QFile::exists(left));
        QTest::qWait(100);
        QVERIFY(!another.hasPendingConnections());
        other.kill();
        other.waitForFinished(3000);
    }

    // The control socket of the menu music's mpv, and of Weather's music's,
    // is in the user's run-time folder (util/RuntimeFiles.h), which no other
    // account can open, never under a name another could take first in the
    // temp folder; asked for as each one starts, so that a folder made again
    // since (or another login session's) is the one used.
    void socketsInTheRunTimeFolder() {
        const QByteArray xdg = qgetenv("XDG_RUNTIME_DIR");
        const auto restore = qScopeGuard([xdg] { qputenv("XDG_RUNTIME_DIR", xdg); });
        QTemporaryDir run(m_dir.path() + QStringLiteral("/run-XXXXXX")),
                      later(m_dir.path() + QStringLiteral("/later-XXXXXX"));
        QVERIFY(run.isValid() && later.isValid());
        qputenv("XDG_RUNTIME_DIR", run.path().toUtf8());
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTRY_COMPARE_WITH_TIMEOUT(sockets().size(), 1, 3000);
        QCOMPARE(QFileInfo(sockets().last()).absolutePath(), run.path());

        qputenv("XDG_RUNTIME_DIR", later.path().toUtf8());
        MenuMusic::hold(QStringLiteral("x"));
        MenuMusic::release(QStringLiteral("x"));
        QTRY_COMPARE_WITH_TIMEOUT(sockets().size(), 2, 3000);
        QCOMPARE(QFileInfo(sockets().last()).absolutePath(), later.path());

        WeatherBackend weather(m_dir.path(), m_dir.path() + QStringLiteral("/data"));
        weather.startMusic();
        QTRY_COMPARE_WITH_TIMEOUT(sockets().size(), 3, 3000);
        QCOMPARE(QFileInfo(sockets().last()).absolutePath(), later.path());
        weather.stopMusic();
    }

    // Ambient Mode's audio ending on its own (a file mpv can't play, the
    // sound card gone), as Weather's music does: the menu music it held off
    // plays again, and nothing of its process is kept.
    void ambientAudioEndingOnItsOwn() {
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        TRY_PLAYING_ON_RECORD(1, 3000);
        AmbientModeBackend ambient(m_dir.path() + QStringLiteral("/data"));
        // Its environment is taken as it starts: the menu music's next mpv plays.
        qputenv("FAKE_MPV_MODE", "fail");
        ambient.startAudio({ m_tune });
        qputenv("FAKE_MPV_MODE", "play");
        QVERIFY(!m_music->playing());
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(ambient.findChildren<QProcess *>().isEmpty(), 3000);
        TRY_PLAYING_ON_RECORD(3, 3000);
    }

    // Weather's music stopped twice (for the setup screen, then as the module
    // is left) while its mpv is slow to go: the menu music it held off waits
    // for the card until that mpv has gone, the second stop or not.
    void weatherMusicStoppedTwice() {
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        TRY_PLAYING_ON_RECORD(1, 3000);
        WeatherBackend weather(m_dir.path(), m_dir.path() + QStringLiteral("/data"));
        // Its environment is taken as it starts: an mpv that won't go when
        // asked, killed after the grace (a second).
        qputenv("FAKE_MPV_MODE", "stubborn");
        weather.startMusic();
        qputenv("FAKE_MPV_MODE", "play");
        QVERIFY(!m_music->playing());
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QTest::qWait(150);      // the trap is set
        weather.stopMusic();
        weather.stopMusic();
        QTest::qWait(850);      // past the menu music's 700 ms, short of the kill
        QVERIFY(!m_music->playing());
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), 3000);
    }

    // Weather's music that mpv can't play is said: the built-in tracks
    // stream, so with no network none can be reached; a list with the user's
    // own files can't be played; and there may be no sound card. ▼ tries it
    // again, and once it plays nothing is said any more, nor once the module
    // is left.
    void weatherMusicThatCantBeReached() {
        WeatherBackend weather(m_dir.path(), m_dir.path() + QStringLiteral("/data"));
        qputenv("FAKE_MPV_MODE", "fail");
        const auto play = qScopeGuard([] { qputenv("FAKE_MPV_MODE", "play"); });
        weather.startMusic();
        QCOMPARE(weather.musicProblem(), QString());
        QSignalSpy changed(&weather, &WeatherBackend::musicStateChanged);
        QTRY_COMPARE_WITH_TIMEOUT(weather.musicProblem(), QStringLiteral("MUSIC: CAN'T BE REACHED"), 3000);
        QVERIFY(!changed.isEmpty());
        QVERIFY(!weather.musicPlaying());

        weather.toggleMusic();
        QCOMPARE(weather.musicProblem(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 2, 3000);
        QTRY_COMPARE_WITH_TIMEOUT(weather.musicProblem(), QStringLiteral("MUSIC: CAN'T BE REACHED"), 3000);
        qputenv("FAKE_MPV_MODE", "play");
        weather.toggleMusic();
        QTRY_COMPARE_WITH_TIMEOUT(starts().size(), 3, 3000);
        QVERIFY(weather.musicPlaying());
        QTest::qWait(200);
        QCOMPARE(weather.musicProblem(), QString());
        weather.stopMusic();

        // The user's own files, one of them at least.
        QDir().mkpath(m_dir.path() + QStringLiteral("/data"));
        QVERIFY(writeFile(weather.music_file_path(), "gone.ogg\nhttp://127.0.0.1:9/a.ogg\n"));
        const auto gone = qScopeGuard([&weather] { QFile::remove(weather.music_file_path()); });
        qputenv("FAKE_MPV_MODE", "fail");
        weather.startMusic();
        QTRY_COMPARE_WITH_TIMEOUT(weather.musicProblem(), QStringLiteral("MUSIC: CAN'T BE PLAYED"), 3000);
        weather.stopMusic();
        QCOMPARE(weather.musicProblem(), QString());
        // Nothing to play it on.
        QVERIFY(soundCard(false));
        weather.startMusic();
        QTRY_COMPARE_WITH_TIMEOUT(weather.musicProblem(), QStringLiteral("MUSIC: NO SOUND CARD"), 3000);
        weather.stopMusic();
    }

    // Weather's and Ambient Mode's mpv (audio/BackgroundMpv): the menu music
    // held off while it plays, paused over its control socket in the run-time
    // folder; asked to end, it is gone a moment later, and the menu music
    // plays again then; ended and waited for, it is gone as end() returns.
    void backgroundMpv() {
        m_music->setSource(m_tune);
        m_music->setWanted(true);
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), 3000);
        const QString song = m_dir.path() + QStringLiteral("/song.ogg");
        QVERIFY(writeFile(song, "OggS"));
        // mpv's control socket, stood in for.
        const QString socket = runtimefiles::path(QStringLiteral("osdos-test-audio.sock"));
        QLocalServer::removeServer(socket);
        QLocalServer control;
        QVERIFY(control.listen(socket));

        BackgroundMpv mpv(QStringLiteral("test"), "[Test] audio");
        QSignalSpy changed(&mpv, &BackgroundMpv::stateChanged);
        QVERIFY(mpv.start({ song }, { QStringLiteral("--shuffle") }, QStringLiteral("osdos-test-audio.sock")));
        QVERIFY(mpv.active());
        QCOMPARE(changed.size(), 1);
        QVERIFY(!m_music->playing());
        QTRY_COMPARE_WITH_TIMEOUT(logged(QStringLiteral("start song.ogg ")).size(), 1, 3000);
        QCOMPARE(sockets().last(), socket);
        QVERIFY(lastAlive());

        QTRY_VERIFY_WITH_TIMEOUT(control.hasPendingConnections(), 3000);
        QLocalSocket *ipc = control.nextPendingConnection();
        QVERIFY(mpv.setPaused(true));
        QVERIFY(mpv.paused());
        QTRY_VERIFY_WITH_TIMEOUT(ipc->bytesAvailable() > 0, 3000);
        QCOMPARE(ipc->readAll(), QByteArray("{\"command\":[\"set_property\",\"pause\",true]}\n"));

        QElapsedTimer asked;
        asked.start();
        mpv.end(false);
        QVERIFY(asked.elapsed() < 300);
        QVERIFY(!mpv.active());
        QVERIFY(!mpv.paused());
        QVERIFY(!mpv.setPaused(false));
        QTRY_VERIFY_WITH_TIMEOUT(!lastAlive(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), 3000);

        QVERIFY(mpv.start({ song }));
        QVERIFY(!m_music->playing());
        QTRY_COMPARE_WITH_TIMEOUT(logged(QStringLiteral("start song.ogg ")).size(), 2, 3000);
        mpv.end(true);
        QVERIFY(!lastAlive());
        QTRY_VERIFY_WITH_TIMEOUT(m_music->playing(), 3000);
    }

    // The control connection all the app's mpvs are reached by
    // (util/MpvSocket): tried until mpv has made its socket, then a command
    // a line of mpv's JSON; none written while it isn't connected, and none
    // tried once it is told to stop.
    void mpvSocket() {
        const QString path = runtimefiles::path(QStringLiteral("osdos-test-socket.sock"));
        QLocalServer::removeServer(path);
        MpvSocket socket(nullptr, 20);
        QVERIFY(!socket.command({ QStringLiteral("quit") }));
        socket.connectTo(path);
        QTest::qWait(100);
        QCOMPARE(socket.state(), QLocalSocket::UnconnectedState);

        // mpv's socket, made a moment after it started.
        QLocalServer control;
        QVERIFY(control.listen(path));
        QTRY_COMPARE_WITH_TIMEOUT(socket.state(), QLocalSocket::ConnectedState, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(control.hasPendingConnections(), 3000);
        QLocalSocket *mpv = control.nextPendingConnection();
        QVERIFY(socket.command({ QStringLiteral("set_property"), QStringLiteral("volume"), 40 }));
        QTRY_VERIFY_WITH_TIMEOUT(mpv->bytesAvailable() > 0, 3000);
        QCOMPARE(mpv->readAll(), QByteArray("{\"command\":[\"set_property\",\"volume\",40]}\n"));

        // Gone, and not asked for again: left unconnected.
        socket.abort();
        socket.connectTo(path);
        socket.stopConnecting();
        QTest::qWait(100);
        QCOMPARE(socket.state(), QLocalSocket::UnconnectedState);
        QVERIFY(!control.hasPendingConnections());
    }
};

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    // The app that endsWithTheApp() kills: a tune played until then.
    if (const QString tune = qEnvironmentVariable("OSDOS_TEST_PLAYS"); !tune.isEmpty()) {
        MenuMusic music;
        music.setSource(tune);
        music.setWanted(true);
        return app.exec();
    }
    MenuMusicTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "menu_music_test.moc"
