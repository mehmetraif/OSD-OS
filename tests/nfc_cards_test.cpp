#include "modules/nfc_reader/NfcDriver.h"
#include "modules/nfc_reader/NfcReaderBackend.h"
#include "modules/nfc_reader/Pn532SerialDriver.h"
#include "util/FileNames.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#ifdef Q_OS_UNIX
#include <atomic>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <sys/resource.h>
#include <thread>
#include <unistd.h>
#endif

// The PN532 driver with ports of the test's own in place of the USB serial
// devices found on the machine.
class StandInPorts : public Pn532SerialDriver {
public:
    QList<SerialPortInfo> ports;
    qint64 retryMs = 10000;

protected:
    QList<SerialPortInfo> candidates() const override { return ports; }
    qint64 retryAfterMs() const override { return retryMs; }
};

#ifdef Q_OS_UNIX
// A PN532 on a terminal of the test's own: it takes the commands the driver
// writes and answers them, or says nothing, as a device that is no reader (or
// a reader that is still starting) does.
class StandInPn532 {
public:
    std::atomic<bool> answers{ true };
    std::atomic<int>  probes{ 0 };   // handshakes begun, three to a probe

    StandInPn532() {
        m_master = posix_openpt(O_RDWR | O_NOCTTY);
        if (m_master < 0 || grantpt(m_master) != 0 || unlockpt(m_master) != 0)
            return;
        path = QString::fromLocal8Bit(ptsname(m_master));
        // Held open, so that the master reads on as the driver closes it.
        m_held = ::open(ptsname(m_master), O_RDWR | O_NOCTTY);
        m_thread = std::thread([this] { run(); });
    }
    ~StandInPn532() {
        m_stop = true;
        if (m_thread.joinable()) m_thread.join();
        ::close(m_held);
        ::close(m_master);
    }
    QString path;

private:
    int m_master = -1, m_held = -1;
    std::atomic<bool> m_stop{ false };
    std::thread m_thread;

    void say(const QByteArray &bytes) { [[maybe_unused]] const auto n = ::write(m_master, bytes.constData(), bytes.size()); }
    void run() {
        QByteArray in;
        while (!m_stop) {
            pollfd p{ m_master, POLLIN, 0 };
            if (::poll(&p, 1, 20) <= 0) continue;
            char buffer[256];
            const auto n = ::read(m_master, buffer, sizeof buffer);
            if (n <= 0) continue;
            in += QByteArray(buffer, int(n));
            for (qsizetype at; (at = in.indexOf("\x55\x55")) >= 0; ++probes)
                in.remove(0, at + 2);
            // 00 FF, length and its checksum, D4, the command, its parameters.
            for (qsizetype at; (at = in.indexOf(QByteArray("\x00\xFF", 2))) >= 0 && in.size() >= at + 6;) {
                const quint8 length = quint8(in.at(at + 2));
                const quint8 command = quint8(in.at(at + 5));
                if (in.size() < at + 4 + length + 2) break;
                in.remove(0, at + 4 + length + 2);
                if (!answers) continue;
                QByteArray data("\xD5", 1);
                data += char(command + 1);
                if (command == 0x02) data += QByteArray("\x32\x01\x06\x07", 4);
                if (command == 0x4A) data += QByteArray("\x01\x01\x00\x04\x08\x04\x04\xA1\xB2\xC3", 10);
                quint8 sum = 0;
                for (const char c : data) sum += quint8(c);
                QByteArray frame("\x00\x00\xFF", 3);
                frame += char(data.size());
                frame += char(0x100 - data.size());
                frame += data;
                frame += char(0x100 - sum);
                say(QByteArray("\x00\x00\xFF\x00\xFF\x00", 6) + frame + QByteArray(1, '\0'));
            }
        }
    }
};
#endif

// A reader of the test's own: there or not, known as an NFC one or not.
class StandInDriver : public NfcDriver {
public:
    StandInDriver(const QString &name, bool nfc) : m_name(name), m_nfc(nfc) {}
    bool present = false;
    bool works = true;     // false: the exchange with it fails
    bool open = false;
    int  looks = 0;
    QString uid;
    QString id() const override { return QStringLiteral("test"); }
    bool ensureConnected() override { ++looks; return open = present; }
    QString deviceName() const override { return open ? m_name : QString(); }
    bool readsNfc() const override { return m_nfc; }
    QString pollUid(bool &ok) override { ok = present && works; return ok ? uid : QString(); }
    void close() override { open = false; }

private:
    QString m_name;
    bool m_nfc;
};

// The log's lines, while a test listens.
static QStringList g_logged;

// An empty file, made.
static bool touch(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly);
}

// An NFC card's file (NfcReaderBackend::writeCardFile), the module off so no
// reader is looked for: a card mapped again keeps its file until the new one
// is written, so a write that fails (a full card) leaves the card as it was,
// and an old file that can't be removed takes the new one back; a long title
// is cut to a name every filesystem takes, never in the middle of a letter.
// And the readers: which of those there is polled, one found again after it
// was lost, and what is a tap of a card and what a card left lying there.
class NfcCardsTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_data;
    const QString m_uid = QStringLiteral("04:A1:B2:C3");

    QString tags() const { return m_data.path() + QStringLiteral("/nfc_tags"); }
    QStringList entries() const {
        return QDir(tags()).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    }

    // The backend with a worker whose samples the test says itself.
    struct Taps {
        NfcReaderBackend nfc;
        NfcPollWorker    worker{ std::vector<std::unique_ptr<NfcDriver>>() };
        QStringList      played;

        explicit Taps(const QString &data) : nfc(data, data, nullptr) {
            QObject::connect(&worker, &NfcPollWorker::sampled, &nfc, &NfcReaderBackend::onSampled);
            QObject::connect(&nfc, &NfcReaderBackend::playbackRequested, &nfc,
                             [this](const QString &path) { played << path; });
            nfc.m_worker = &worker;
            nfc.m_pollingEnabled = true;
            nfc.setModuleActive(true);
        }
        ~Taps() { nfc.m_worker = nullptr; }
        void sample(const QString &uid, int times = 1) {
            for (int i = 0; i < times; ++i)
                emit worker.sampled(true, uid, QStringLiteral("Reader"), {});
        }
        void lost(int times = 1) {
            for (int i = 0; i < times; ++i)
                emit worker.sampled(false, {}, {}, {});
        }
    };

private slots:
    void initTestCase() { QVERIFY(m_data.isValid()); }

    void remap() {
        NfcReaderBackend nfc(m_data.path(), m_data.path(), nullptr);
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Dune (2021)"), QStringLiteral("/films/dune.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Dune (2021).txt") }));
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Alien"), QStringLiteral("/films/alien.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Alien.txt") }));
        QCOMPARE(nfc.mappedTitleForUid(m_uid), QStringLiteral("Alien"));

        // A file named by hand with its extension in capitals: mapped again,
        // it is the one replaced, under its own name for the same title, so
        // no second file claims the card.
        QVERIFY(QFile::rename(tags() + QStringLiteral("/Alien.txt"), tags() + QStringLiteral("/Alien.TXT")));
        nfc.reloadMapping();
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Alien"), QStringLiteral("/films/aliens.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Alien.TXT") }));
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Aliens"), QStringLiteral("/films/aliens.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Aliens.txt") }));
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Alien"), QStringLiteral("/films/alien.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Alien.txt") }));
#ifdef Q_OS_UNIX
        // A full card: nothing more can be written, so the new file can't be,
        // and the card plays what it did. (A file size limit, which holds for
        // root too.)
        std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &limit), 0);
        const rlimit full{ 1, limit.rlim_max };
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &full), 0);
        const bool written = nfc.writeCardFile(m_uid, QStringLiteral("Blade Runner"),
                                               QStringLiteral("/films/blade-runner.mkv"), QString());
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &limit), 0);
        QVERIFY(!written);
        QCOMPARE(entries(), QStringList({ QStringLiteral("Alien.txt") }));
        QCOMPARE(nfc.mappedTitleForUid(m_uid), QStringLiteral("Alien"));

        // The old file can't be removed (a folder in its place): the new one
        // is taken back, so no two files claim the card.
        QVERIFY(QFile::remove(tags() + QStringLiteral("/Alien.txt")));
        QVERIFY(QDir().mkpath(tags() + QStringLiteral("/Alien.txt/inside")));
        QVERIFY(!nfc.writeCardFile(m_uid, QStringLiteral("Blade Runner"),
                                   QStringLiteral("/films/blade-runner.mkv"), QString()));
        QCOMPARE(entries(), QStringList({ QStringLiteral("Alien.txt") }));
        QVERIFY(QDir(tags() + QStringLiteral("/Alien.txt")).removeRecursively());
#endif
    }

    // The format a YouTube card hands yt-dlp, character for character: H.264
    // first at the resolution's height, 480 lines for one it doesn't offer.
    void youtubeFormat() {
        NfcReaderBackend nfc(m_data.path(), m_data.path(), nullptr);
        const auto format = [](int height) {
            return QStringLiteral("bestvideo[height<=?%1][vcodec^=avc1]+bestaudio/bestvideo[height<=?%1]+bestaudio/"
                                  "best[height<=?%1]/best").arg(height);
        };
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("480p")), format(480));
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("720p")), format(720));
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("1080p")), format(1080));
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("360p")), format(480));
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("2160p")), format(480));
        QCOMPARE(nfc.ytdlFormatForResolution(QString()), format(480));
        QCOMPARE(nfc.ytdlFormatForResolution(QStringLiteral("720p")),
                 QStringLiteral("bestvideo[height<=?720][vcodec^=avc1]+bestaudio/bestvideo[height<=?720]+bestaudio/"
                                "best[height<=?720]/best"));
    }

    void longTitle() {
        NfcReaderBackend nfc(m_data.path(), m_data.path(), nullptr);
        // Two bytes a letter, then four (a letter of two UTF-16 halves).
        for (const QString &title : { QString(300, QChar(0x00E4)), QString::fromUtf8("\xF0\x9F\x98\x80").repeated(100) }) {
            QVERIFY(nfc.writeCardFile(QStringLiteral("04:00:00:01"), title, QStringLiteral("/films/long.mkv"), QString()));
            const QStringList written = QDir(tags()).entryList({ QStringLiteral("*.txt") }, QDir::Files);
            QCOMPARE(written.size(), 1);
            const QString name = written.first();
            QVERIFY(name.toUtf8().size() <= 255);
            QCOMPARE(QString::fromUtf8(name.toUtf8()), name);
            QVERIFY(name.startsWith(title.left(10)));
            QVERIFY(QFile::remove(tags() + QLatin1Char('/') + name));
        }
        // The cut keeps to whole letters, and a name's own rules after it.
        QCOMPARE(safeFileName(QStringLiteral("ab") + QString::fromUtf8("\xF0\x9F\x98\x80"), QLatin1Char(' '), 3),
                 QStringLiteral("ab"));
        QCOMPARE(safeFileName(QStringLiteral("abc d"), QLatin1Char(' '), 0, QStringLiteral("file"), 4),
                 QStringLiteral("abc"));
    }

    // Auto Show Subtitles saved in its old form, On or Off (true or false),
    // shows as On and Forced Only, as Local Files' does.
    void oldSubtitleSetting() {
        NfcReaderBackend nfc(m_data.path(), m_data.path(), nullptr);
        QSignalSpy options(&nfc, &NfcReaderBackend::dynamicOptionsReady);
        nfc.get_auto_subtitles_options();
        QCOMPARE(options.size(), 1);
        QCOMPARE(options.first().at(0).toString(), QStringLiteral("auto_subtitles"));
        QHash<QString, QVariant> old;
        QStringList order;
        for (const QVariant &option : options.first().at(1).toList()) {
            old.insert(option.toMap().value("id").toString(), option.toMap().value("old"));
            order << option.toMap().value("label").toString();
        }
        // In the order every module's Subtitles has.
        QCOMPARE(order, QStringList({ "Off", "Forced Only", "On" }));
        QCOMPARE(old.value("on"), QVariant(true));
        QCOMPARE(old.value("forced"), QVariant(false));
        QVERIFY(!old.value("off").isValid());

        // And its player plays it so (autoSubtitlesChoice()): the old forms
        // as On and Forced Only, the new as they are, nothing saved (or
        // something no choice is) as the default, Forced Only.
        QCOMPARE(nfc.autoSubtitlesChoice(QVariant(true)), QStringLiteral("on"));
        QCOMPARE(nfc.autoSubtitlesChoice(QVariant(false)), QStringLiteral("forced"));
        for (const QString &choice : { QStringLiteral("forced"), QStringLiteral("on"), QStringLiteral("off") })
            QCOMPARE(nfc.autoSubtitlesChoice(choice), choice);
        QCOMPARE(nfc.autoSubtitlesChoice(QVariant()), QStringLiteral("forced"));
        QCOMPARE(nfc.autoSubtitlesChoice(QString()), QStringLiteral("forced"));
        QCOMPARE(nfc.autoSubtitlesChoice(QStringLiteral("sometimes")), QStringLiteral("forced"));
    }

    // Subtitle Language's names come from the one list the app has, in Local
    // Files' folder.
    void subtitleLanguagesFromLocalFilesList() {
        QTemporaryDir app;
        QVERIFY(QDir().mkpath(app.path() + QStringLiteral("/modules/local_files")));
        QFile list(app.path() + QStringLiteral("/modules/local_files/iso639-1.json"));
        QVERIFY(list.open(QIODevice::WriteOnly));
        list.write(R"([{"id":"de","label":"German"}])");
        list.close();
        NfcReaderBackend nfc(app.path(), m_data.path(), nullptr);
        QSignalSpy options(&nfc, &NfcReaderBackend::dynamicOptionsReady);
        nfc.get_subtitle_languages();
        QCOMPARE(options.size(), 1);
        QCOMPARE(options.first().at(0).toString(), QStringLiteral("sub_lang"));
        const QVariantList languages = options.first().at(1).toList();
        QCOMPARE(languages.size(), 2);
        QCOMPARE(languages.at(1).toMap().value("label").toString(), QStringLiteral("German"));
    }

    // A PN532 the user has no permission on (its node not yet given to them by
    // scripts/setup-nfc-reader.sh) is not taken for a device that isn't one: it
    // is said once as a warning, the problem names the script, and each pass
    // tries it again, so once the user has access it is opened with no
    // restart. A regular file stands in for the node: opened, it isn't a
    // terminal, so it is no PN532, and is then rejected as any other.
    void readerWithoutPermission() {
#if !defined(Q_OS_LINUX) && !defined(Q_OS_BSD4)
        QSKIP("The PN532 driver opens serial ports on Linux, macOS and the BSDs");
#else
        QTemporaryDir dev;
        QVERIFY(dev.isValid());
        const QString node = dev.path() + QStringLiteral("/ttyUSB0");
        QVERIFY(touch(node));
        QVERIFY(QFile::setPermissions(node, {}));
        {
            QFile probe(node);
            if (probe.open(QIODevice::ReadWrite))
                QSKIP("This user opens a file it has no permission on (root)");
        }
        StandInPorts driver;
        driver.ports = { SerialPortInfo{ node, QStringLiteral("1a86:7523"), QStringLiteral("USB Serial") } };
        const QString problem = QStringLiteral("No access to ") + node + QStringLiteral(": run scripts/setup-nfc-reader.sh");
        const QRegularExpression said(QStringLiteral("^\\[NfcReader\\] ") + QRegularExpression::escape(node)
                                      + QStringLiteral(" can't be opened: .+\\. Run scripts/setup-nfc-reader\\.sh "
                                                       "to give this user access to it$"));
        g_logged.clear();
        const QtMessageHandler previous = qInstallMessageHandler(
            [](QtMsgType type, const QMessageLogContext &, const QString &message) {
                if (type == QtWarningMsg)
                    g_logged << message;
            });
        const auto restore = qScopeGuard([previous] { qInstallMessageHandler(previous); });

        QVERIFY(!driver.ensureConnected());
        QCOMPARE(driver.problem(), problem);
        QVERIFY(!driver.ensureConnected());
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(driver.problem(), problem);
        QCOMPARE(g_logged.size(), 1);
        QVERIFY2(said.match(g_logged.first()).hasMatch(), qPrintable(g_logged.first()));

        // Access given: the next pass opens it, and the problem is gone.
        QVERIFY(QFile::setPermissions(node, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(driver.problem(), QString());

        // Unplugged and plugged in again without permission: said again.
        QVERIFY(QFile::setPermissions(node, {}));
        driver.ports.clear();
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(driver.problem(), QString());
        driver.ports = { SerialPortInfo{ node, QStringLiteral("1a86:7523"), QStringLiteral("USB Serial") } };
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(driver.problem(), problem);
        QCOMPARE(g_logged.size(), 2);
#endif
    }

    // A card left on the reader is one tap, whatever the reader misses of it:
    // a sample without it, or an exchange lost, which ends the connection for
    // a moment. Its video starts again only once it has been lifted. One not
    // matched is asked for again as the reader comes back.
    void aCardLeftOnTheReaderIsOneTap() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        Taps taps(data.path());
        NfcReaderBackend &nfc = taps.nfc;
        const QString other = QStringLiteral("04:00:11:22");
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Dune"), QStringLiteral("/films/dune.mkv"), QString()));
        QVERIFY(nfc.writeCardFile(other, QStringLiteral("Alien"), QStringLiteral("/films/alien.mkv"), QString()));
        const QStringList dune{ QStringLiteral("/films/dune.mkv") };

        taps.sample({}, 3);
        QCOMPARE(taps.played, QStringList());
        taps.sample(m_uid, 3);
        QCOMPARE(taps.played, dune);
        QCOMPARE(nfc.cardState(), QStringLiteral("matched"));
        // The film over, the card still there, missed once, and once more.
        nfc.resetAfterPlayback();
        taps.sample(m_uid);
        taps.sample({});
        taps.sample(m_uid);
        taps.sample({});
        taps.sample(m_uid);
        QCOMPARE(taps.played, dune);
        // The connection lost, however long it takes to come back.
        taps.lost(4);
        QVERIFY(!nfc.readerConnected());
        taps.sample(m_uid, 2);
        QVERIFY(nfc.readerConnected());
        QCOMPARE(taps.played, dune);
        QCOMPARE(nfc.cardState(), QStringLiteral("none"));
        // Nor as the module is left and opened again, a sample missed between.
        nfc.setModuleActive(false);
        taps.sample({});
        nfc.setModuleActive(true);
        taps.sample(m_uid);
        QCOMPARE(taps.played, dune);
        // Lifted, and put back; and another card in its place at once.
        taps.sample({}, 2);
        taps.sample(m_uid);
        QCOMPARE(taps.played, dune + dune);
        nfc.resetAfterPlayback();
        taps.sample(other);
        QCOMPARE(taps.played, dune + dune + QStringList{ QStringLiteral("/films/alien.mkv") });
        nfc.resetAfterPlayback();

        // A card with no file: the screen says so, and goes on saying it over
        // a sample missed and a connection lost.
        taps.sample({}, 2);
        const QString unknown = QStringLiteral("04:99:88:77");
        taps.sample(unknown);
        QCOMPARE(nfc.cardState(), QStringLiteral("unmatched"));
        taps.sample({});
        QCOMPARE(nfc.cardState(), QStringLiteral("unmatched"));
        taps.lost();
        QCOMPARE(nfc.cardState(), QStringLiteral("none"));
        taps.sample(unknown);
        QCOMPARE(nfc.cardState(), QStringLiteral("unmatched"));
        QCOMPARE(nfc.cardUid(), unknown);
        taps.sample({}, 2);
        QCOMPARE(nfc.cardState(), QStringLiteral("none"));
    }

    // A tag file edited while the app runs is what the next tap plays; one
    // removed plays no more.
    void aTapReadsTheCardsFile() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        Taps taps(data.path());
        NfcReaderBackend &nfc = taps.nfc;
        QVERIFY(nfc.writeCardFile(m_uid, QStringLiteral("Dune"), QStringLiteral("/films/dune.mkv"), QString()));
        const auto tap = [&] {
            taps.played.clear();
            nfc.resetAfterPlayback();
            taps.sample({}, 2);
            taps.sample(m_uid);
            return taps.played;
        };
        QCOMPARE(tap(), QStringList({ QStringLiteral("/films/dune.mkv") }));
        const QString path = data.path() + QStringLiteral("/nfc_tags/Dune.txt");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write((m_uid + QStringLiteral("\n/films/dune 2.mkv\n")).toUtf8());
        file.close();
        QCOMPARE(tap(), QStringList({ QStringLiteral("/films/dune 2.mkv") }));
        QVERIFY(QFile::remove(path));
        QCOMPARE(tap(), QStringList());
        QCOMPARE(nfc.cardState(), QStringLiteral("unmatched"));
    }

    // An NFC reader goes before a smart card slot, which PC/SC names as well:
    // looked for first, and still once the slot is all there is. Lost, the
    // slot is the reader again.
    void anNfcReaderGoesBeforeACardSlot() {
        auto slotDriver = std::make_unique<StandInDriver>(QStringLiteral("Card slot"), false);
        auto nfcDriver = std::make_unique<StandInDriver>(QStringLiteral("PN532"), true);
        StandInDriver &slot = *slotDriver, &reader = *nfcDriver;
        std::vector<std::unique_ptr<NfcDriver>> drivers;
        drivers.push_back(std::move(slotDriver));
        drivers.push_back(std::move(nfcDriver));
        NfcPollWorker worker(std::move(drivers));
        QStringList names;
        connect(&worker, &NfcPollWorker::sampled, this,
                [&names](bool connected, const QString &, const QString &name) { names << (connected ? name : QString()); });
        const auto polled = [&](bool detecting = true) {
            if (detecting) worker.m_sinceDetect.invalidate();
            worker.poll();
            return names.last();
        };
        QCOMPARE(polled(), QString());
        slot.present = reader.present = true;
        QCOMPARE(polled(), QStringLiteral("PN532"));
        QVERIFY(!slot.open);
        // The slot alone, until the reader is plugged in.
        reader.present = false;
        QCOMPARE(polled(), QString());
        QCOMPARE(polled(), QStringLiteral("Card slot"));
        const int looks = reader.looks;
        QCOMPARE(polled(false), QStringLiteral("Card slot"));
        QCOMPARE(reader.looks, looks);
        QCOMPARE(polled(), QStringLiteral("Card slot"));
        QCOMPARE(reader.looks, looks + 1);
        reader.present = true;
        QCOMPARE(polled(), QStringLiteral("PN532"));
        QVERIFY(!slot.open);
        // Connected to the reader, nothing else is looked for.
        const int slotLooks = slot.looks;
        QCOMPARE(polled(), QStringLiteral("PN532"));
        QCOMPARE(slot.looks, slotLooks);
    }

    // A port that doesn't answer is tried three times in all, a while apart,
    // and then left alone till it is plugged in again (each try resets an
    // Arduino); one that had a reader on it is tried until it answers.
    void aPortIsTriedAgain() {
#if !defined(Q_OS_LINUX) && !defined(Q_OS_BSD4)
        QSKIP("The PN532 driver opens serial ports on Linux, macOS and the BSDs");
#else
        StandInPn532 chip;
        if (chip.path.isEmpty())
            QSKIP("No pseudo-terminal here");
        const QList<SerialPortInfo> port{ { chip.path, QStringLiteral("1a86:7523"), QStringLiteral("USB Serial") } };
        const auto probes = [&chip] {
            const int begun = chip.probes.exchange(0);
            return (begun + 2) / 3;
        };
        StandInPorts driver;
        driver.ports = port;
        chip.answers = false;
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(probes(), 1);
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(probes(), 0);
        driver.retryMs = 0;
        QVERIFY(!driver.ensureConnected());
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(probes(), 2);
        QVERIFY(!driver.ensureConnected());
        QCOMPARE(probes(), 0);
        // Plugged in again, still starting at the first try.
        driver.ports.clear();
        QVERIFY(!driver.ensureConnected());
        driver.ports = port;
        QVERIFY(!driver.ensureConnected());
        chip.answers = true;
        QVERIFY(driver.ensureConnected());
        QCOMPARE(driver.deviceName(), QStringLiteral("PN532 v1.6 (%1)").arg(chip.path));
        bool ok = false;
        QCOMPARE(driver.pollUid(ok), QStringLiteral("04:A1:B2:C3"));
        QVERIFY(ok);
        // It says nothing for a while, longer than a port gets.
        chip.answers = false;
        driver.pollUid(ok);
        QVERIFY(!ok);
        driver.close();
        driver.retryMs = 10000;
        for (int i = 0; i < 4; ++i)
            QVERIFY(!driver.ensureConnected());
        chip.answers = true;
        QVERIFY(driver.ensureConnected());
#endif
    }

    // What the NFC screen says comes from the poll thread: the module on, the
    // reader pinned (NFC_SERIAL_DEVICE) to a node the user has no permission
    // on, the backend's readerProblem names it and the script, with no reader
    // connected; access given, it is gone at the next detection.
    void readerProblemReachesTheScreen() {
#if !defined(Q_OS_LINUX) && !defined(Q_OS_BSD4)
        QSKIP("The PN532 driver opens serial ports on Linux, macOS and the BSDs");
#else
        QTemporaryDir dev;
        QVERIFY(dev.isValid());
        const QString node = dev.path() + QStringLiteral("/ttyACM0");
        QVERIFY(touch(node));
        QVERIFY(QFile::setPermissions(node, {}));
        {
            QFile probe(node);
            if (probe.open(QIODevice::ReadWrite))
                QSKIP("This user opens a file it has no permission on (root)");
        }
        qputenv("OSDOS_NFC_SERIAL_DEVICE", node.toUtf8());
        const auto unset = qScopeGuard([] { qunsetenv("OSDOS_NFC_SERIAL_DEVICE"); });

        NfcReaderBackend nfc(m_data.path(), m_data.path(), nullptr);
        QSignalSpy changed(&nfc, &NfcReaderBackend::readerConnectedChanged);
        nfc.onSettingChanged(QStringLiteral("com.osdos.nfc_reader"), QStringLiteral("enabled"), true);
        QTRY_COMPARE_WITH_TIMEOUT(nfc.readerProblem(),
                                  QStringLiteral("No access to ") + node + QStringLiteral(": run scripts/setup-nfc-reader.sh"),
                                  5000);
        QVERIFY(!nfc.readerConnected());
        QVERIFY(changed.size() >= 1);
        QCOMPARE(nfc.property("readerProblem").toString(), nfc.readerProblem());

        QVERIFY(QFile::setPermissions(node, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QTRY_COMPARE_WITH_TIMEOUT(nfc.readerProblem(), QString(), 5000);
        QVERIFY(!nfc.readerConnected());
        nfc.onSettingChanged(QStringLiteral("com.osdos.nfc_reader"), QStringLiteral("enabled"), false);
#endif
    }
};

QTEST_GUILESS_MAIN(NfcCardsTest)
#include "nfc_cards_test.moc"
