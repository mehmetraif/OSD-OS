#include "AppCore.h"
#include "modules/arcade/ArcadeBackend.h"
#include "modules/arcade/ProgramInstaller.h"
#include "modules/arcade/Recomp.h"
#include "util/TarGz.h"
#include "util/ZipFiles.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include <cstring>
#ifdef OSDOS_MINIZIP
#include <minizip/zip.h>
#include <zlib.h>
#endif

// CPS-2 Recomp, the Arcade's third engine (src/modules/arcade/Recomp.h):
// which release each system downloads and where its programs end up, its
// archives unpacked (a .tar.gz for Linux, a zip for Windows and macOS: made
// here by the test, with names of the test's own) from a stand-in for its
// project's releases, checked against their SHA-256, the user's folder and
// portable.txt kept through a download again, and taken away again; with
// none of it on a system its project has no release for. The sets it plays
// (its list, made up here with CRCs of the test's own files) checked as its
// programs look for their files, and the engine a game plays in, its
// choices and its list on the Arcade screen and the tree, with it installed
// and not, against a stand-in for MAME.
class RecompTest : public QObject {
    Q_OBJECT

    // A file of an archive made here: its path in the archive, its bytes,
    // its mode; a folder's path ends with "/", a link's type is '2'.
    struct Item {
        QString path;
        QByteArray data;
        int mode = 0644;
        char type = '0';
    };

    static void writeFile(const QString &path, const QByteArray &data = QByteArray()) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(path));
        f.write(data);
    }
    static QByteArray contents(const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }

    // A tar archive as GNU tar writes one: a ustar header a file, a name
    // over 100 bytes in a ././@LongLink entry before it.
    static QByteArray header(const QByteArray &name, qint64 size, int mode, char type, bool gnu = true) {
        QByteArray h(512, '\0');
        std::memcpy(h.data(), name.constData(), std::min<qsizetype>(name.size(), 100));
        std::memcpy(h.data() + 100, QByteArray::number(mode, 8).rightJustified(7, '0').constData(), 7);
        std::memcpy(h.data() + 108, "0000000", 7);
        std::memcpy(h.data() + 116, "0000000", 7);
        std::memcpy(h.data() + 124, QByteArray::number(size, 8).rightJustified(11, '0').constData(), 11);
        std::memcpy(h.data() + 136, "15030341140", 11);
        h[156] = type;
        std::memcpy(h.data() + 257, gnu ? "ustar  " : "ustar\0" "00", 8);
        std::memset(h.data() + 148, ' ', 8);
        int sum = 0;
        for (char c : std::as_const(h))
            sum += static_cast<unsigned char>(c);
        const QByteArray checksum = QByteArray::number(sum, 8).rightJustified(6, '0');
        std::memcpy(h.data() + 148, checksum.constData(), 6);
        h[154] = '\0';
        h[155] = ' ';
        return h;
    }
    static QByteArray padded(const QByteArray &data) {
        return data + QByteArray((512 - data.size() % 512) % 512, '\0');
    }
    static QByteArray tar(const QList<Item> &items) {
        QByteArray out;
        for (const Item &item : items) {
            const QByteArray name = item.path.toUtf8();
            const bool folder = item.path.endsWith(QLatin1Char('/'));
            if (name.size() > 100) {
                out += header("././@LongLink", name.size() + 1, 0644, 'L');
                out += padded(name + '\0');
            }
            const char type = folder ? '5' : item.type;
            out += header(name.left(100), type == '0' ? item.data.size() : 0, folder ? 0755 : item.mode, type);
            if (type == '0')
                out += padded(item.data);
        }
        return out + QByteArray(1024, '\0');
    }
    static QByteArray gzip(const QByteArray &data) {
#ifdef OSDOS_MINIZIP
        z_stream z{};
        deflateInit2(&z, 6, Z_DEFLATED, 15 + 16, 8, Z_DEFAULT_STRATEGY);
        QByteArray out(int(deflateBound(&z, uLong(data.size()))) + 64, '\0');
        z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()));
        z.avail_in = uInt(data.size());
        z.next_out = reinterpret_cast<Bytef *>(out.data());
        z.avail_out = uInt(out.size());
        deflate(&z, Z_FINISH);
        out.resize(qsizetype(z.total_out));
        deflateEnd(&z);
        return out;
#else
        return data;
#endif
    }
    // A zip as a Mac's ditto or Linux's zip makes one, made on Unix: each
    // file's mode in its external attributes.
    static QByteArray zip(const QList<Item> &items, const QString &scratch) {
#ifdef OSDOS_MINIZIP
        const QString path = scratch + QStringLiteral("/made.zip");
        QFile::remove(path);
        zipFile file = zipOpen64(QFile::encodeName(path).constData(), 0);
        for (const Item &item : items) {
            const bool folder = item.path.endsWith(QLatin1Char('/'));
            zip_fileinfo info{};
            const unsigned kind = folder ? 0040000 : item.type == '2' ? 0120000 : 0100000;
            info.external_fa = uLong((kind | unsigned(folder ? 0755 : item.mode)) << 16);
            zipOpenNewFileInZip4_64(file, item.path.toUtf8().constData(), &info, nullptr, 0, nullptr, 0, nullptr,
                                    folder ? 0 : Z_DEFLATED, folder ? 0 : 6, 0, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY,
                                    nullptr, 0, (3 << 8) | 20, 1 << 11, 0);
            if (!folder)
                zipWriteInFileInZip(file, item.data.constData(), unsigned(item.data.size()));
            zipCloseFileInZip(file);
        }
        zipClose(file, nullptr);
        return contents(path);
#else
        Q_UNUSED(items)
        Q_UNUSED(scratch)
        return QByteArray();
#endif
    }

    // The made-up games' files: a file's bytes are its name's, so each has
    // a CRC-32 of its own.
    static QByteArray romData(const QString &name) { return "the made-up file " + name.toUtf8() + "\n"; }
    static QJsonArray romList(const QStringList &names) {
        QJsonArray list;
        for (const QString &name : names)
            list.append(QJsonArray{ name, QStringLiteral("%1").arg(recomp::crc32Of(romData(name)), 8, 16, QLatin1Char('0')) });
        return list;
    }
    // A list of the sets CPS-2 Recomp plays, as scripts/make-recomp-sets.py
    // writes one, of two made-up games: a CPS-2 one, tfightu (parent
    // tfight, Japan's tfightj also playing), and a CPS-1 one, tbrawl.
    static void writeCheckCatalog(const QString &appRoot) {
        const QJsonObject screen{ { "width", 384 }, { "height", 224 }, { "refresh", 59.637405 } };
        const QJsonObject fighter{
            { "id", "fighter" }, { "name", "Test Fighter" }, { "set", "tfightu" }, { "parent", "tfight" },
            { "setName", "Test Fighter (USA 990101)" }, { "board", "cps2" }, { "players", 2 },
            { "buttons", QJsonArray{ "Punch", "Kick" } }, { "display", QJsonArray{ "widescreen" } }, { "screen", screen },
            { "files", QJsonObject{ { "program", romList({ "tfu.03", "tf.05" }) },
                                    { "graphics", romList({ "tf.13m", "tf.15m" }) },
                                    { "sound_program", romList({ "tf.01" }) }, { "samples", romList({ "tf.11m" }) },
                                    { "key", romList({ "tfightu.key" }) } } },
            { "others", QJsonArray{ QJsonObject{ { "set", "tfightj" }, { "name", "Test Fighter (Japan 990101)" },
                                                 { "program", romList({ "tfj.03", "tf.05" }) },
                                                 { "key", romList({ "tfightj.key" }) } } } } };
        const QJsonObject brawler{
            { "id", "brawler" }, { "name", "Test Brawler" }, { "set", "tbrawl" }, { "parent", "tbrawl" },
            { "setName", "Test Brawler (World 900101)" }, { "board", "cps1" }, { "players", 3 }, { "screen", screen },
            { "files", QJsonObject{ { "program", romList({ "tb.11f" }) }, { "graphics", romList({ "tb.7a" }) },
                                    { "sound_program", romList({ "tb.12b" }) }, { "samples", romList({ "tb.11c" }) },
                                    { "key", QJsonArray{} } } },
            { "others", QJsonArray{} } };
        writeFile(appRoot + QStringLiteral("/modules/arcade/recomp-sets.json"),
                  QJsonDocument(QJsonObject{ { "version", "2.1.0" }, { "games", QJsonArray{ fighter, brawler } },
                                             { "leftOut", QJsonObject{} } })
                      .toJson());
    }
    // A set's zip of those files (a file's bytes changed where named so).
    static void writeSetZip(const QString &path, const QStringList &names, const QString &changed = QString()) {
        QList<Item> items;
        for (const QString &name : names)
            items << Item{ name, name == changed ? QByteArray("another dump of it\n") : romData(name), 0644 };
        QTemporaryDir scratch;
        writeFile(path, zip(items, scratch.path()));
    }
    // A set's folder of those files.
    static void writeSetFolder(const QString &path, const QStringList &names, const QString &changed = QString()) {
        for (const QString &name : names)
            writeFile(path + QLatin1Char('/') + name, name == changed ? QByteArray("another dump of it\n") : romData(name));
    }
    static QStringList fighterFiles() {
        return { "tfu.03", "tf.05", "tf.13m", "tf.15m", "tf.01", "tf.11m", "tfightu.key" };
    }
    static QStringList brawlerFiles() { return { "tb.11f", "tb.7a", "tb.12b", "tb.11c" }; }

    // MAME as far as the module asks it: -listxml for the made-up sets, as
    // CPS-2 and CPS-1 games of Capcom's, and for galaga.
    static constexpr const char *kFakeMame = R"SH(#!/bin/sh
machine() {
	case "$1" in
	tfightu) echo '<machine name="tfightu" sourcefile="capcom/cps2.cpp" cloneof="tfight" romof="tfight"><description>Test Fighter (USA 990101)</description><year>1999</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="0" width="384" height="224" refresh="59.637405"/><input players="2"/><driver status="good"/></machine>' ;;
	tfight) echo '<machine name="tfight" sourcefile="capcom/cps2.cpp"><description>Test Fighter (Euro 990101)</description><year>1999</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="0" width="384" height="224" refresh="59.637405"/><input players="2"/><driver status="good"/></machine>' ;;
	tfightj) echo '<machine name="tfightj" sourcefile="capcom/cps2.cpp" cloneof="tfight" romof="tfight"><description>Test Fighter (Japan 990101)</description><year>1999</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="0" width="384" height="224" refresh="59.637405"/><input players="2"/><driver status="good"/></machine>' ;;
	tbrawl) echo '<machine name="tbrawl" sourcefile="capcom/cps1.cpp"><description>Test Brawler (World 900101)</description><year>1990</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="0" width="384" height="224" refresh="59.637405"/><input players="3"/><driver status="good"/></machine>' ;;
	tvert) echo '<machine name="tvert" sourcefile="capcom/cps2.cpp"><description>Test Vertical (World 000101)</description><year>2000</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="270" width="384" height="224" refresh="59.637405"/><input players="2"/><driver status="good"/></machine>' ;;
	galaga) echo '<machine name="galaga" sourcefile="namco/galaga.cpp"><description>Galaga (Namco rev. B)</description><year>1981</year><manufacturer>Namco</manufacturer><input players="2"/><driver status="good"/></machine>' ;;
	*) return 1 ;;
	esac
}
case "$1" in
-listxml)
	shift
	[ "$1" = "-nodtd" ] && shift
	echo '<?xml version="1.0"?>'
	echo '<mame build="0.276 (test)" debug="no" mameconfig="10">'
	for name in "$@"; do
		machine "$name"
	done
	echo '</mame>'
	exit 0
	;;
esac
exit 0
)SH";

    // An app's and a data folder with the stand-in MAME, the made-up list
    // and the games folder; CPS-2 Recomp installed or not (its launcher
    // where the release puts it, for Linux on x86_64).
    struct Setup {
        QTemporaryDir data;
        QString games;
        QString folder;
        explicit Setup(bool installed) {
            games = data.path() + QStringLiteral("/media/Games/Arcade");
            writeFile(data.path() + QStringLiteral("/bin/mame"), kFakeMame);
            QFile::setPermissions(data.path() + QStringLiteral("/bin/mame"),
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            writeCheckCatalog(data.path());
            folder = recomp::installFolder(data.path());
            if (installed)
                install();
        }
        void install() const {
            writeFile(recomp::launcherPath(folder, QStringLiteral("linux-x86_64")), "a stand-in launcher\n");
        }
    };
    // A backend on a setup, the folder read and MAME's answers in, and its
    // check of CPS-2 Recomp's sets done.
    static void readAll(ArcadeBackend &arcade) {
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompChecking(), 10000);
    }
    static QStringList ids(const QVariantList &rows, const char *key = "id") {
        QStringList out;
        for (const QVariant &row : rows)
            out << row.toMap().value(QLatin1String(key)).toString();
        return out;
    }

    // The release's archives as the stand-in serves them, by their path.
    QHash<QByteArray, QByteArray> m_served;
    QTcpServer m_server;
    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()); }
    static QString sha256(const QByteArray &data) {
        return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    }
    // What a download leaves behind: its archive, its folder, the folder
    // set aside for it.
    static QStringList leftovers(const QString &root) {
        QStringList found;
        QDirIterator parts(root, { QStringLiteral("*.part"), QStringLiteral("*.old") },
                           QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (parts.hasNext())
            found.append(parts.next());
        return found;
    }

    // An app's folder with the list of the sets CPS-2 Recomp plays: without
    // it nothing of the engine is offered.
    static void writeCatalog(const QString &appRoot) {
        writeFile(appRoot + QStringLiteral("/modules/arcade/recomp-sets.json"),
                  contents(QStringLiteral(TESTS_DIR "/data/recomp/recomp-sets.json")));
    }

    // A release's files for Linux and Windows, in CPS2Recomp/ (Windows'
    // with .exe), and the version it says it is.
    static QList<Item> release(const QString &top, const QString &exe, const QByteArray &version = "2.1.0") {
        return { { top + QLatin1Char('/'), {}, 0755, '5' },
                 { top + QStringLiteral("/cps2recomp-launcher") + exe, "a stand-in launcher\n", 0755 },
                 { top + QStringLiteral("/tfight") + exe, "a stand-in game\n", 0755 },
                 { top + QStringLiteral("/SOURCE.txt"),
                   "Source for this version (GPL-3.0): https://example.invalid/cps2recomp/tree/v" + version + "\n" },
                 { top + QStringLiteral("/licenses/a-very-long-name-of-a-licence-file-that-goes-past-a-tar-header-"
                                        "s-hundred-bytes-of-name.txt"),
                   "a licence\n" } };
    }

private slots:
    void initTestCase() {
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = m_server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const QByteArray request = socket->readAll();
                const QByteArray path = request.split(' ').value(1).split('?').first();
                if (m_served.contains(path))
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(m_served.value(path).size())
                                  + "\r\nConnection: close\r\n\r\n" + m_served.value(path));
                else
                    socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
    }

    // Each system's release, as the project names its archives, the SHA-256
    // engines.env pins for each, and where the programs are once it is in:
    // beside the launcher, or in macOS's app; none on the BSDs.
    void systems() {
        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("arm64")), QStringLiteral("linux-arm64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("x86_64")), QStringLiteral("linux-x86_64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("windows"), QStringLiteral("x86_64")), QStringLiteral("windows-x64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("macos"), QStringLiteral("arm64")), QStringLiteral("macos"));
        QCOMPARE(recomp::systemOf(QStringLiteral("macos"), QStringLiteral("x86_64")), QStringLiteral("macos"));
        QCOMPARE(recomp::systemOf(QStringLiteral("windows"), QStringLiteral("arm64")), QString());
        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("arm")), QString());
        QCOMPARE(recomp::systemOf(QStringLiteral("freebsd"), QStringLiteral("x86_64")), QString());
        QCOMPARE(recomp::systemOf(QStringLiteral("openbsd"), QStringLiteral("arm64")), QString());
        QVERIFY(recomp::unavailableReason(QStringLiteral("freebsd"), QStringLiteral("x86_64")).contains(QStringLiteral("BSD")));
        QCOMPARE(recomp::unavailableReason(QStringLiteral("linux"), QStringLiteral("arm64")), QString());

        QCOMPARE(recomp::archiveName(QStringLiteral("linux-arm64")), QStringLiteral("CPS2Recomp-linux-arm64.tar.gz"));
        QCOMPARE(recomp::archiveName(QStringLiteral("linux-x86_64")), QStringLiteral("CPS2Recomp-linux-x86_64.tar.gz"));
        QCOMPARE(recomp::archiveName(QStringLiteral("windows-x64")), QStringLiteral("CPS2Recomp-windows-x64.zip"));
        QCOMPARE(recomp::archiveName(QStringLiteral("macos")), QStringLiteral("CPS2Recomp-macOS.zip"));
        QCOMPARE(recomp::archiveName(QString()), QString());
        QCOMPARE(recomp::archiveUrl(QStringLiteral("linux-arm64")).toString(),
                 QStringLiteral("https://github.com/tmcleroy/cps2recomp/releases/download/v%1/CPS2Recomp-linux-arm64.tar.gz")
                     .arg(recomp::version()));
        QVERIFY(recomp::archiveUrl(QString()).isEmpty());
        // The SHA-256 pinned beside the version, a system each.
        QFile env(QStringLiteral(TESTS_DIR "/../scripts/engines.env"));
        QVERIFY(env.open(QIODevice::ReadOnly));
        QHash<QString, QString> pinned;
        for (const QByteArray &line : env.readAll().split('\n')) {
            const qsizetype equals = line.indexOf('=');
            if (line.startsWith("RECOMP_") && equals > 0)
                pinned.insert(QString::fromLatin1(line.left(equals)), QString::fromLatin1(line.mid(equals + 1)));
        }
        QCOMPARE(recomp::version(), pinned.value(QStringLiteral("RECOMP_VERSION")));
        QCOMPARE(recomp::sha256Of(QStringLiteral("linux-arm64")), pinned.value(QStringLiteral("RECOMP_LINUX_ARM64_SHA256")));
        QCOMPARE(recomp::sha256Of(QStringLiteral("linux-x86_64")), pinned.value(QStringLiteral("RECOMP_LINUX_X86_64_SHA256")));
        QCOMPARE(recomp::sha256Of(QStringLiteral("windows-x64")), pinned.value(QStringLiteral("RECOMP_WINDOWS_X64_SHA256")));
        QCOMPARE(recomp::sha256Of(QStringLiteral("macos")), pinned.value(QStringLiteral("RECOMP_MACOS_SHA256")));
        for (const QString &system : { QStringLiteral("linux-arm64"), QStringLiteral("linux-x86_64"),
                                       QStringLiteral("windows-x64"), QStringLiteral("macos") })
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(system)).hasMatch(),
                     qPrintable(system));
        // The linux-arm64 archive's, as its release's SHA256SUMS.txt has it.
        QCOMPARE(recomp::sha256Of(QStringLiteral("linux-arm64")),
                 QStringLiteral("3ca578eb9e89730b194acf13dbd114e09c1fd55a46e240a74e6b595aad7853a8"));

        const QString folder = recomp::installFolder(QStringLiteral("/data"));
        QCOMPARE(folder, QStringLiteral("/data/arcade/cps2recomp"));
        QCOMPARE(recomp::programPath(folder, QStringLiteral("linux-arm64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2"));
        QCOMPARE(recomp::programPath(folder, QStringLiteral("linux-x86_64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2"));
        QCOMPARE(recomp::programPath(folder, QStringLiteral("windows-x64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2.exe"));
        QCOMPARE(recomp::programPath(folder, QStringLiteral("macos"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/CPS-2 Recomp.app/Contents/MacOS/sfa2"));
        QCOMPARE(recomp::launcherPath(folder, QStringLiteral("windows-x64")),
                 QStringLiteral("/data/arcade/cps2recomp/cps2recomp-launcher.exe"));
        QCOMPARE(recomp::archiveProgram(QStringLiteral("linux-arm64")), QStringLiteral("cps2recomp-launcher"));
        QCOMPARE(recomp::archiveProgram(QStringLiteral("windows-x64")), QStringLiteral("cps2recomp-launcher.exe"));
        QCOMPARE(recomp::archiveProgram(QStringLiteral("macos")),
                 QStringLiteral("CPS-2 Recomp.app/Contents/MacOS/cps2recomp-launcher"));
        QCOMPARE(recomp::archiveProgram(QString()), QString());

        // The installer's source for each: the user's folder and portable.txt
        // kept, portable.txt made.
        const ProgramInstaller::Source source = ProgramInstaller::recomp(QStringLiteral("/data"), QStringLiteral("macos"));
        QVERIFY(source.available);
        QCOMPARE(source.target, folder);
        QCOMPARE(source.keep, QStringList({ "user", "portable.txt" }));
        QCOMPARE(source.touch, QStringList({ "portable.txt" }));
        QCOMPARE(source.sha256, recomp::sha256Of(QStringLiteral("macos")));
        QVERIFY(!ProgramInstaller::recomp(QStringLiteral("/data"), QString()).available);
    }

#ifdef OSDOS_MINIZIP
    // A .tar.gz read and unpacked (TarGz): its folders and files, a long
    // name's ././@LongLink, an executable kept so, a link and a name that
    // would leave the folder passed over, the size refused past its limit,
    // and a damaged one.
    void tarGz() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString archive = dir.path() + QStringLiteral("/a.tar.gz");
        QList<Item> items = release(QStringLiteral("CPS2Recomp"), QString());
        items << Item{ QStringLiteral("CPS2Recomp/link"), {}, 0777, '2' }
              << Item{ QStringLiteral("../outside.txt"), "out\n", 0644 };
        writeFile(archive, gzip(tar(items)));
        QString error;
        const QStringList names = targz::list(archive, &error);
        QCOMPARE(error, QString());
        QVERIFY(names.contains(QStringLiteral("CPS2Recomp/")));
        QVERIFY(names.contains(QStringLiteral("CPS2Recomp/cps2recomp-launcher")));
        QVERIFY(names.contains(items.at(4).path));
        const QString out = dir.path() + QStringLiteral("/out");
        QCOMPARE(targz::extract(archive, out, 1 << 20), QString());
        QCOMPARE(contents(out + QStringLiteral("/CPS2Recomp/tfight")), QByteArray("a stand-in game\n"));
        QVERIFY(QFileInfo(out + QStringLiteral("/CPS2Recomp/tfight")).isExecutable());
        QVERIFY(!QFileInfo(out + QStringLiteral("/CPS2Recomp/SOURCE.txt")).isExecutable());
        QCOMPARE(contents(out + QLatin1Char('/') + items.at(4).path), QByteArray("a licence\n"));
        QVERIFY(!QFileInfo::exists(out + QStringLiteral("/CPS2Recomp/link")));
        QVERIFY(!QFileInfo::exists(dir.path() + QStringLiteral("/outside.txt")));
        // Beyond the most it may be unpacked: refused.
        QVERIFY(!targz::extract(archive, dir.path() + QStringLiteral("/small"), 10).isEmpty());
        // Cut short, or not one at all.
        const QByteArray whole = contents(archive);
        writeFile(archive, whole.left(whole.size() / 2));
        QVERIFY(targz::list(archive, &error).isEmpty());
        QVERIFY(!error.isEmpty());
        writeFile(archive, "not an archive at all");
        QVERIFY(!targz::extract(archive, dir.path() + QStringLiteral("/none"), 1 << 20).isEmpty());
    }

    // A zip made on Unix (ZipFiles): its files with their CRC-32, an
    // executable kept so, a link passed over.
    void zipFiles() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString archive = dir.path() + QStringLiteral("/a.zip");
        QList<Item> items{ { QStringLiteral("CPS-2 Recomp.app/"), {}, 0755, '5' },
                           { QStringLiteral("CPS-2 Recomp.app/Contents/MacOS/tfight"), "a stand-in game\n", 0755 },
                           { QStringLiteral("CPS-2 Recomp.app/Contents/Info.plist"), "<plist/>\n", 0644 },
                           { QStringLiteral("CPS-2 Recomp.app/Contents/link"), "Info.plist", 0777, '2' } };
        writeFile(archive, zip(items, dir.path()));
        QString error;
        const QList<zipfiles::Entry> entries = zipfiles::entries(archive, &error);
        QCOMPARE(error, QString());
        QCOMPARE(entries.size(), 3);
        QCOMPARE(entries.at(0).name, QStringLiteral("CPS-2 Recomp.app/Contents/MacOS/tfight"));
        QCOMPARE(entries.at(0).crc, quint32(crc32(0, reinterpret_cast<const Bytef *>("a stand-in game\n"), 16)));
        const QString out = dir.path() + QStringLiteral("/out");
        QCOMPARE(zipfiles::extract(archive, out, 1 << 20), QString());
        QVERIFY(QFileInfo(out + QStringLiteral("/CPS-2 Recomp.app/Contents/MacOS/tfight")).isExecutable());
        QVERIFY(!QFileInfo(out + QStringLiteral("/CPS-2 Recomp.app/Contents/Info.plist")).isExecutable());
        QVERIFY(!QFileInfo::exists(out + QStringLiteral("/CPS-2 Recomp.app/Contents/link")));
        QVERIFY(!zipfiles::extract(archive, dir.path() + QStringLiteral("/small"), 4).isEmpty());
        QVERIFY(!QFileInfo::exists(dir.path() + QStringLiteral("/small")));
        writeFile(archive, "not a zip");
        QVERIFY(zipfiles::entries(archive, &error).isEmpty());
        QVERIFY(!error.isEmpty());
    }

    // Settings → Arcade → CPS-2 Recomp's download on each system, from a
    // stand-in for the project's release: the archive checked against its
    // SHA-256, unpacked, the folder the launcher is in put in place with an
    // empty portable.txt; a wrong archive leaves nothing; a download again
    // keeps the user's folder and portable.txt; Remove takes it all away.
    void install_data() {
        QTest::addColumn<QString>("os");
        QTest::addColumn<QString>("arch");
        QTest::addColumn<QString>("programs");   // where they are, from the installed folder
        QTest::addColumn<QString>("exe");
        QTest::newRow("linux-arm64") << "linux" << "arm64" << "" << "";
        QTest::newRow("linux-x86_64") << "linux" << "x86_64" << "" << "";
        QTest::newRow("windows-x64") << "windows" << "x86_64" << "" << ".exe";
        QTest::newRow("macos") << "macos" << "arm64" << "/CPS-2 Recomp.app/Contents/MacOS" << "";
    }
    void install() {
        QFETCH(QString, os);
        QFETCH(QString, arch);
        QFETCH(QString, programs);
        QFETCH(QString, exe);
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        AppCore core(data.path(), data.path());
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        arcade.setRecompSystem(os, arch);
        const QString system = recomp::systemOf(os, arch);
        const bool mac = system == QLatin1String("macos");
        const auto made = [&](const QByteArray &version) {
            if (mac) {
                QList<Item> items;
                const QString app = QStringLiteral("CPS-2 Recomp.app");
                items << Item{ app + QStringLiteral("/"), {}, 0755, '5' }
                      << Item{ app + QStringLiteral("/Contents/MacOS/cps2recomp-launcher"), "a stand-in launcher\n", 0755 }
                      << Item{ app + QStringLiteral("/Contents/MacOS/tfight"), "a stand-in game\n", 0755 }
                      << Item{ app + QStringLiteral("/Contents/Resources/SOURCE.txt"),
                               "Source: https://example.invalid/cps2recomp/tree/v" + version + "\n" };
                return zip(items, data.path());
            }
            const QList<Item> items = release(QStringLiteral("CPS2Recomp"), exe, version);
            return system == QLatin1String("windows-x64") ? zip(items, data.path()) : gzip(tar(items));
        };
        const QByteArray path = "/release/" + recomp::archiveName(system).toLatin1();
        m_served.insert(path, made("2.1.0"));
        QSignalSpy changed(&arcade, &ArcadeBackend::recompChanged);
        const QString folder = recomp::installFolder(data.path());

        QVariantMap info = arcade.recompInfo();
        QCOMPARE(info.value(QStringLiteral("offered")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("installed")).toBool(), false);
        QCOMPARE(info.value(QStringLiteral("canDownload")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("archive")).toString(), recomp::archiveName(system));
        QCOMPARE(info.value(QStringLiteral("pinned")).toString(), recomp::version());

        // A wrong archive: nothing of it in place, nothing left behind.
        arcade.setRecompArchive(QUrl(base() + QString::fromLatin1(path)), QString(64, QLatin1Char('0')));
        arcade.downloadRecomp();
        QVERIFY(arcade.recompDownloading());
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompDownloading(), 10000);
        QVERIFY2(arcade.recompMessage().contains(QStringLiteral("not the file expected")), qPrintable(arcade.recompMessage()));
        QVERIFY(!QFileInfo::exists(folder));
        QCOMPARE(leftovers(data.path()), QStringList());
        QVERIFY(!arcade.recompInstalled());

        // The right one.
        arcade.setRecompArchive(QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        changed.clear();
        arcade.downloadRecomp();
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompDownloading(), 10000);
        QCOMPARE(arcade.recompMessage(), QString());
        QVERIFY(changed.size() >= 2);
        QCOMPARE(arcade.recompProgress(), 100);
        const QString game = recomp::programPath(folder, system, QStringLiteral("tfight"));
        QCOMPARE(game, folder + programs + QStringLiteral("/tfight") + exe);
        QCOMPARE(contents(game), QByteArray("a stand-in game\n"));
        if (exe.isEmpty())
            QVERIFY(QFileInfo(game).isExecutable());
        QVERIFY(QFileInfo(folder + QStringLiteral("/portable.txt")).isFile());
        QCOMPARE(QFileInfo(folder + QStringLiteral("/portable.txt")).size(), 0);
        QCOMPARE(leftovers(data.path()), QStringList());
        QVERIFY(arcade.recompInstalled());
        info = arcade.recompInfo();
        QCOMPARE(info.value(QStringLiteral("installed")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
        QCOMPARE(info.value(QStringLiteral("folder")).toString(), folder);

        // The games' settings and saves (its user folder), and portable.txt
        // as the user has it, kept through a download again: a newer one.
        writeFile(folder + QStringLiteral("/user/Test Fighter/settings.ini"), "widescreen=1\n");
        writeFile(folder + QStringLiteral("/portable.txt"), "kept\n");
        m_served.insert(path, made("2.2.0"));
        arcade.setRecompArchive(QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        arcade.downloadRecomp();
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompDownloading(), 10000);
        QCOMPARE(arcade.recompMessage(), QString());
        QCOMPARE(arcade.recompInfo().value(QStringLiteral("version")).toString(), QStringLiteral("2.2.0"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(contents(folder + QStringLiteral("/portable.txt")), QByteArray("kept\n"));
        QCOMPARE(leftovers(data.path()), QStringList());

        // Removed: all of it, and nothing of the engine after.
        changed.clear();
        arcade.removeRecomp();
        QVERIFY(arcade.recompRemoving());
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompRemoving(), 10000);
        QVERIFY(!QFileInfo::exists(folder));
        QVERIFY(!arcade.recompInstalled());
        QCOMPARE(arcade.recompInfo().value(QStringLiteral("installed")).toBool(), false);
        QVERIFY(changed.size() >= 2);
    }
#endif

    // A set checked as its program looks for its files (recomp::checkSet()):
    // in its zip by their CRC-32 whatever their names, the parent's zip
    // beside it for what a clone takes from it, another region's program
    // and key, a CPS-2 key needed and a CPS-1 needing none; in a folder by
    // their names, each read for its CRC-32; and what a failing set says.
    void checkSets() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeCheckCatalog(dir.path());
        const recomp::Catalog catalog = recomp::readCatalog(dir.path() + QStringLiteral("/modules/arcade/recomp-sets.json"));
        QCOMPARE(catalog.version, QStringLiteral("2.1.0"));
        QCOMPARE(catalog.games.size(), 2);
        const recomp::Game *fighter = catalog.gameOf(QStringLiteral("tfightu"));
        QVERIFY(fighter);
        QCOMPARE(catalog.gameOf(QStringLiteral("tfightj")), fighter);
        QCOMPARE(catalog.gameOf(QStringLiteral("tfight")), nullptr);   // the parent alone isn't one it plays
        QCOMPARE(catalog.gameOf(QStringLiteral("galaga")), nullptr);
        QCOMPARE(fighter->id, QStringLiteral("fighter"));
        QCOMPARE(fighter->refresh, 59.637405);
        QVERIFY(!fighter->cps1);
        const recomp::Game *brawler = catalog.gameOf(QStringLiteral("tbrawl"));
        QVERIFY(brawler && brawler->cps1);
        // Its CRC-32 is zip's.
        QCOMPARE(recomp::crc32Of("123456789"), quint32(0xCBF43926));

        const QString games = dir.path() + QStringLiteral("/games");
        const auto check = [&](const QString &set, const QString &file) {
            return recomp::checkSet(*catalog.gameOf(set), set, games + QLatin1Char('/') + file);
        };
        // Whole, the files under names of their own.
        QList<Item> renamed;
        for (const QString &name : fighterFiles())
            renamed << Item{ QStringLiteral("dump/") + name.toUpper(), romData(name), 0644 };
        writeFile(games + QStringLiteral("/tfightu.zip"), zip(renamed, dir.path()));
        recomp::Verdict verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QVERIFY(verdict.stamps.contains(games + QStringLiteral("/tfightu.zip")));
        QCOMPARE(verdict.stamps.value(games + QStringLiteral("/tfight.zip")), QStringLiteral("none"));
        // A clone's: what it shares in its parent's zip beside it.
        writeSetZip(games + QStringLiteral("/tfightu.zip"), { "tfu.03", "tfightu.key" });
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY(!verdict.ok);
        QCOMPARE(verdict.problem, QStringLiteral("The set has no tf.05 (CRC32 %1): it may be in tfight.zip, which should be beside it")
                                      .arg(recomp::crc32Of(romData("tf.05")), 8, 16, QLatin1Char('0')));
        writeSetZip(games + QStringLiteral("/tfight.zip"), { "tf.05", "tf.13m", "tf.15m", "tf.01", "tf.11m" });
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QVERIFY(verdict.stamps.value(games + QStringLiteral("/tfight.zip")) != QLatin1String("none"));
        // Another dump of a file: not the one it is made from.
        writeSetZip(games + QStringLiteral("/tfight.zip"), { "tf.05", "tf.13m", "tf.15m", "tf.01", "tf.11m" }, "tf.13m");
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY(!verdict.ok);
        QVERIFY2(verdict.problem.startsWith(QStringLiteral("The set has no tf.13m (CRC32 ")), qPrintable(verdict.problem));
        writeSetZip(games + QStringLiteral("/tfight.zip"), { "tf.05", "tf.13m", "tf.15m", "tf.01", "tf.11m" });
        // A CPS-2 game's key is needed.
        writeSetZip(games + QStringLiteral("/tfightu.zip"), { "tfu.03" });
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY(!verdict.ok);
        QVERIFY2(verdict.problem.startsWith(QStringLiteral("The set has no tfightu.key")), qPrintable(verdict.problem));
        // Another region's set, its own program and key, the rest its
        // parent's; and one named for it whose own files aren't there but
        // the game's own set's are, as the program takes those then.
        writeSetZip(games + QStringLiteral("/tfightj.zip"), { "tfj.03", "tfightj.key" });
        verdict = check(QStringLiteral("tfightj"), QStringLiteral("tfightj.zip"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        writeSetZip(games + QStringLiteral("/tfightj.zip"), { "tfj.03" });
        verdict = check(QStringLiteral("tfightj"), QStringLiteral("tfightj.zip"));
        QVERIFY(!verdict.ok);
        QVERIFY2(verdict.problem.startsWith(QStringLiteral("The set has no tfightj.key")), qPrintable(verdict.problem));
        writeSetZip(games + QStringLiteral("/tfightu.zip"), { "tfu.03", "tfightu.key" });
        verdict = check(QStringLiteral("tfightj"), QStringLiteral("tfightj.zip"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        // A CPS-1 game in a folder of its files: no key; one file another
        // dump, one missing.
        writeSetFolder(games + QStringLiteral("/tbrawl"), brawlerFiles());
        verdict = check(QStringLiteral("tbrawl"), QStringLiteral("tbrawl"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QVERIFY(verdict.stamps.value(games + QStringLiteral("/tbrawl")).startsWith(QStringLiteral("folder:")));
        writeSetFolder(games + QStringLiteral("/tbrawl"), { "tb.7a" }, "tb.7a");
        verdict = check(QStringLiteral("tbrawl"), QStringLiteral("tbrawl"));
        QVERIFY(!verdict.ok);
        QCOMPARE(verdict.problem, QStringLiteral("tb.7a is not the file CPS-2 Recomp is made from (CRC32 %1, expected %2)")
                                      .arg(recomp::crc32Of("another dump of it\n"), 8, 16, QLatin1Char('0'))
                                      .arg(recomp::crc32Of(romData("tb.7a")), 8, 16, QLatin1Char('0')));
        QFile::remove(games + QStringLiteral("/tbrawl/tb.7a"));
        verdict = check(QStringLiteral("tbrawl"), QStringLiteral("tbrawl"));
        QCOMPARE(verdict.problem, QStringLiteral("Missing file: tb.7a"));
        // Not a zip at all.
        writeFile(games + QStringLiteral("/tfightu.zip"), "not a zip");
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY(!verdict.ok);
        QCOMPARE(verdict.problem, QStringLiteral("tfightu.zip is not a zip or 7z file it can read"));
    }

    // The engine a game plays in. Not installed: nothing of CPS-2 Recomp
    // anywhere, its sets MAME's as before. Installed: its sets that pass
    // its check play in it on Auto, which says so, a game's options offer
    // it beside MAME (and FinalBurn Neo where it has the set), a choice of
    // MAME is kept, and the CPS-2 Recomp list (the Arcade screen's filter,
    // Menu Filters' and Start Filter's choices, the tree's folder) holds
    // them; a set that fails it, or one it doesn't know, is never offered
    // it, and its details say what fails. What the check said is kept,
    // and a set changed is checked again. Taken away, all of it goes.
    void engineChoice() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(false);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tfightj.zip"), { "tfj.03", "tfightj.key" });
        writeSetFolder(setup.games + QStringLiteral("/tbrawl"), brawlerFiles(), "tb.7a");   // another dump
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        AppCore core(setup.data.path(), setup.data.path());
        const QString module = QStringLiteral("com.osdos.arcade");
        {
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
            connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
            readAll(arcade);
            QVERIFY(!arcade.recompInstalled());
            for (const char *set : { "tfightu", "tfightj", "tbrawl", "galaga" }) {
                QCOMPARE(arcade.engineOf(QLatin1String(set)), QStringLiteral("mame"));
                QVERIFY(!ids(arcade.engineChoices(QLatin1String(set))).contains(QStringLiteral("cps2recomp")));
                QVERIFY(!arcade.gameDetails(QLatin1String(set)).contains(QStringLiteral("recomp")));
            }
            QVERIFY(!ids(arcade.filters()).contains(QStringLiteral("cps2recomp")));
            QCOMPARE(arcade.filterGames(QStringLiteral("cps2recomp"), 0, 10), QVariantList());
            QVERIFY(!ids(arcade.requestEntries(QStringLiteral("top")).toList(), "path").contains(QStringLiteral("cps2recomp")));
            QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
            arcade.menuFilterOptions();
            arcade.startFilterOptions();
            QTRY_COMPARE(options.size(), 2);
            QVERIFY(!ids(options.at(0).at(1).toList()).contains(QStringLiteral("cps2recomp")));
            QVERIFY(!ids(options.at(1).at(1).toList()).contains(QStringLiteral("cps2recomp")));
            QVERIFY(!QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-check.json")));

            // Installed (as a download ends): in use at once.
            setup.install();
            QSignalSpy changed(&arcade, &ArcadeBackend::gamesChanged);
            arcade.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(arcade.recompVerdict(QStringLiteral("tfightu")) && !arcade.recompChecking(), 10000);
            QVERIFY(!changed.isEmpty());
            QVERIFY(arcade.recompInstalled());
            QVERIFY(arcade.recompPlays(QStringLiteral("tfightu")));
            // Japan's set: its own program and key, the rest from the USA
            // set's zip beside it, as the program looks there.
            QVERIFY(arcade.recompPlays(QStringLiteral("tfightj")));
            QVERIFY(!arcade.recompPlays(QStringLiteral("tbrawl")));
            QVERIFY(!arcade.recompPlays(QStringLiteral("galaga")));
            QCOMPARE(arcade.recompVerdict(QStringLiteral("galaga")), nullptr);
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("cps2recomp"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightj")), QStringLiteral("cps2recomp"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("galaga")), QStringLiteral("mame"));
            const QVariantList choices = arcade.engineChoices(QStringLiteral("tfightu"));
            QCOMPARE(ids(choices), QStringList({ "auto", "mame", "cps2recomp" }));
            QCOMPARE(choices.at(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Auto (CPS-2 Recomp)"));
            QCOMPARE(choices.at(2).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("CPS-2 Recomp"));
            QVERIFY(choices.at(0).toMap().value(QStringLiteral("current")).toBool());
            QCOMPARE(ids(arcade.engineChoices(QStringLiteral("tbrawl"))), QStringList({ "auto", "mame" }));
            QCOMPARE(ids(arcade.engineChoices(QStringLiteral("galaga"))), QStringList({ "auto", "mame" }));
            QCOMPARE(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("engine")).toString(),
                     QStringLiteral("cps2recomp"));
            QVERIFY(arcade.gameDetails(QStringLiteral("tbrawl")).value(QStringLiteral("recomp")).toString()
                        .startsWith(QStringLiteral("tb.7a is not the file CPS-2 Recomp is made from")));
            QVERIFY(!arcade.gameDetails(QStringLiteral("galaga")).contains(QStringLiteral("recomp")));
            // Its list: the games it plays.
            const QVariantList filters = arcade.filters();
            QVERIFY(ids(filters).contains(QStringLiteral("cps2recomp")));
            for (const QVariant &f : filters) {
                if (f.toMap().value(QStringLiteral("id")) == QLatin1String("cps2recomp")) {
                    QCOMPARE(f.toMap().value(QStringLiteral("name")).toString(), QStringLiteral("CPS-2 Recomp"));
                    QCOMPARE(f.toMap().value(QStringLiteral("count")).toInt(), 2);
                }
            }
            QCOMPARE(ids(arcade.filterGames(QStringLiteral("cps2recomp"), 0, 10), "set"),
                     QStringList({ "tfightj", "tfightu" }));
            QVERIFY(ids(arcade.requestEntries(QStringLiteral("top")).toList(), "path").contains(QStringLiteral("cps2recomp")));
            QCOMPARE(ids(arcade.requestEntries(QStringLiteral("cps2recomp")).toList(), "game"),
                     QStringList({ "tfightj", "tfightu" }));
            options.clear();
            arcade.menuFilterOptions();
            arcade.startFilterOptions();
            QTRY_COMPARE(options.size(), 2);
            QVERIFY(ids(options.at(0).at(1).toList()).contains(QStringLiteral("cps2recomp")));
            QVERIFY(ids(options.at(1).at(1).toList()).contains(QStringLiteral("cps2recomp")));
            // Settings' page counts them.
            QVariantMap info = arcade.recompInfo();
            QCOMPARE(info.value(QStringLiteral("games")).toInt(), 2);
            QCOMPARE(info.value(QStringLiteral("failed")).toInt(), 1);
            QCOMPARE(info.value(QStringLiteral("checking")).toBool(), false);

            // MAME chosen for one of its games: kept, and Auto again.
            arcade.setEngine(QStringLiteral("tfightu"), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
            QVERIFY(arcade.engineChoices(QStringLiteral("tfightu")).at(1).toMap().value(QStringLiteral("current")).toBool());
            arcade.setEngine(QStringLiteral("tfightu"), QStringLiteral("cps2recomp"));
            QCOMPARE(core.get_setting(module, QStringLiteral("engines")).toMap().value(QStringLiteral("tfightu")).toString(),
                     QStringLiteral("cps2recomp"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("cps2recomp"));
            arcade.setEngine(QStringLiteral("tfightu"), QStringLiteral("mame"));
            // Chosen for a set it doesn't play: as Auto has it.
            arcade.setEngine(QStringLiteral("tbrawl"), QStringLiteral("cps2recomp"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("mame"));
            QVERIFY(arcade.engineChoices(QStringLiteral("tbrawl")).at(0).toMap().value(QStringLiteral("current")).toBool());
        }
        // What the check said, kept for the next start: the set as it was
        // isn't read again (its stamp the same); one changed is.
        const QString kept = setup.data.path() + QStringLiteral("/arcade/recomp-check.json");
        QVERIFY(QFileInfo::exists(kept));
        QVERIFY(contents(kept).contains("\"tfightu\""));
        writeSetFolder(setup.games + QStringLiteral("/tbrawl"), { "tb.7a" });
        {
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
            connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
            readAll(arcade);
            QTRY_VERIFY_WITH_TIMEOUT(arcade.recompVerdict(QStringLiteral("tbrawl")), 10000);
            QVERIFY(arcade.recompPlays(QStringLiteral("tbrawl")));
            QVERIFY(arcade.recompPlays(QStringLiteral("tfightu")));
            // The choices kept through the start: MAME, and CPS-2 Recomp
            // now that it plays the set.
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("cps2recomp"));
            // Taken away: nothing of it after.
            arcade.removeRecomp();
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompRemoving(), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
            QVERIFY(!arcade.recompPlays(QStringLiteral("tfightj")));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightj")), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("mame"));
            QVERIFY(!ids(arcade.filters()).contains(QStringLiteral("cps2recomp")));
            QVERIFY(!ids(arcade.engineChoices(QStringLiteral("tbrawl"))).contains(QStringLiteral("cps2recomp")));
        }
    }

    // Where its project has no release (the BSDs), or the app no list of
    // the sets it plays: Settings' row dimmed (no capability), and nothing
    // to download.
    void notOffered() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        AppCore core(data.path(), data.path());
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
        const auto capabilities = [&] {
            options.clear();
            arcade.machineCapabilities();
            return options.value(0).value(1).toStringList();
        };
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
        QVERIFY(capabilities().contains(QStringLiteral("cps2recomp")));
        for (const char *os : { "freebsd", "openbsd" }) {
            arcade.setRecompSystem(QLatin1String(os), QStringLiteral("x86_64"));
            QVERIFY(!capabilities().contains(QStringLiteral("cps2recomp")));
            const QVariantMap info = arcade.recompInfo();
            QCOMPARE(info.value(QStringLiteral("offered")).toBool(), false);
            QCOMPARE(info.value(QStringLiteral("canDownload")).toBool(), false);
            QVERIFY(info.value(QStringLiteral("why")).toString().contains(QStringLiteral("BSD")));
        }
        // Nothing downloads there.
        arcade.downloadRecomp();
        QTRY_VERIFY(!arcade.recompDownloading());
        QVERIFY(!QFileInfo::exists(recomp::installFolder(data.path())));
        // An app without the list: not offered anywhere.
        QTemporaryDir bare;
        AppCore bareCore(bare.path(), bare.path());
        ArcadeBackend without(bare.path(), bare.path(), &bareCore, nullptr);
        without.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
        QSignalSpy bareOptions(&without, &ArcadeBackend::dynamicOptionsReady);
        without.machineCapabilities();
        QVERIFY(!bareOptions.value(0).value(1).toStringList().contains(QStringLiteral("cps2recomp")));

        // Its row in Settings → Arcade, beside MAME's and FinalBurn Neo's,
        // waiting on the capability.
        QFile manifest(QStringLiteral(TESTS_DIR "/../modules/arcade/manifest.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const QJsonArray rows = QJsonDocument::fromJson(manifest.readAll()).object().value(QLatin1String("settings")).toArray();
        QStringList keys;
        QJsonObject row;
        for (const QJsonValue &v : rows) {
            keys << v.toObject().value(QLatin1String("key")).toString();
            if (keys.last() == QLatin1String("cps2recomp"))
                row = v.toObject();
        }
        QCOMPARE(keys.indexOf(QStringLiteral("cps2recomp")), keys.indexOf(QStringLiteral("fbneo")) + 1);
        QCOMPARE(row.value(QLatin1String("type")).toString(), QStringLiteral("module_view"));
        QCOMPARE(row.value(QLatin1String("params")).toObject().value(QLatin1String("recomp")).toBool(), true);
        const QJsonObject need = row.value(QLatin1String("requires_capability")).toObject();
        QCOMPARE(need.value(QLatin1String("name")).toString(), QStringLiteral("cps2recomp"));
        QCOMPARE(need.value(QLatin1String("slot")).toString(), QStringLiteral("machineCapabilities"));
        QVERIFY(!need.value(QLatin1String("reason")).toString().isEmpty());
    }
};

QTEST_GUILESS_MAIN(RecompTest)
#include "recomp_test.moc"
