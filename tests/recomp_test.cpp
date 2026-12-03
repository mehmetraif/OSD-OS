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
// none of it on a system its project has no release for.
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
