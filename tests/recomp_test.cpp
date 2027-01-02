#include "util/PartialDownload.h"
#include "AppCore.h"
#include "input/ControllerProfile.h"
#include "modetest/GameMode.h"
#include "modules/arcade/ArcadeBackend.h"
#include "modules/arcade/Libretro.h"
#include "modules/arcade/PadHold.h"
#include "modules/arcade/ProgramInstaller.h"
#include "modules/arcade/Recomp.h"
#include "modules/arcade/RecompNet.h"
#include "range_server.h"
#include "util/DisplayHandoff.h"
#include "util/GzFile.h"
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
#include <QNetworkDatagram>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QUdpSocket>
#include <QtTest>

#include <cstring>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef OSDOS_MINIZIP
#include <minizip/zip.h>
#include <zlib.h>
#endif

// The Arcade's recomp engines (src/modules/arcade/Recomp.h), CPS-2 Recomp
// their first project, as modules/arcade/recomp-projects.json has it, its
// pins from engines.env: which release each system downloads and where its
// programs end up, its
// archives unpacked (a .tar.gz for Linux, a zip for Windows and macOS: made
// here by the test, with names of the test's own) from a stand-in for its
// project's releases, checked against their SHA-256, the user's folder and
// portable.txt kept through a download again, and taken away again; with
// none of it on a system its project has no release for. The sets it plays
// (its list, made up here with CRCs of the test's own files) checked as its
// programs look for their files, and the engine a game plays in, its
// choices and its list on the Arcade screen and the tree, with it installed
// and not, against a stand-in for MAME. A game started in a stand-in for its
// program the test writes: its arguments, folder and environment, the
// screen handed over, its own video mode, how it ended (played, refused,
// crashed, never started) and the play time; and Coin and Start held on a
// stand-in pad ending it, a tap not. And two projects installed side by
// side: Auto's order, a game's choice between them, each its own list, and
// one taken away leaving the other as it was. And their games played
// together: each project's lobby read from a stand-in for its service beside
// a stand-in for RetroArch's, its matches listed with RetroArch's rooms,
// joined, watched and hosted in the stand-in program with the arguments its
// project takes; on the local network, a game hosted by one backend
// announced to another, which lists it, joins it and watches it, until the
// game ends.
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
    // tfight, Japan's tfightj also playing), and a CPS-1 one, tbrawl
    // (Japan's tbrawlj too, with graphics of its own).
    // file: its name beside the projects' file; withFighter and withBrawler:
    // which of the two it lists.
    static void writeCheckCatalog(const QString &appRoot, const QString &file = QStringLiteral("recomp-sets.json"),
                                  bool withFighter = true, bool withBrawler = true) {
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
            { "others", QJsonArray{ QJsonObject{ { "set", "tbrawlj" }, { "name", "Test Brawler (Japan 900101)" },
                                                 { "program", romList({ "tbj.11f" }) }, { "key", QJsonArray{} },
                                                 { "graphics", romList({ "tbj.7a" }) } } } } };
        QJsonArray games;
        if (withFighter)
            games << fighter;
        if (withBrawler)
            games << brawler;
        writeFile(appRoot + QStringLiteral("/modules/arcade/") + file,
                  QJsonDocument(QJsonObject{ { "version", "2.1.0" }, { "games", games }, { "leftOut", QJsonObject{} } })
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
    // A 7z archive of those files (their names in it, their bytes) as the
    // LZMA SDK reads one, made here: the files stored one after another
    // (7-Zip's Copy method) in a single folder, the table plain after them
    // with each file's size, CRC-32 and name.
    static QByteArray sevenZip(const QList<std::pair<QString, QByteArray>> &entries) {
        // 7z's numbers: as many bytes after the first as its top bits say.
        const auto number = [](quint64 v) {
            int extra = 0;
            while (extra < 8 && v >= (quint64(1) << (7 * (extra + 1))))
                ++extra;
            QByteArray out;
            out += char(extra == 8 ? 0xFF : ((0xFF << (8 - extra)) & 0xFF) | int(v >> (8 * extra)));
            for (int i = 0; i < extra; ++i)
                out += char((v >> (8 * i)) & 0xFF);
            return out;
        };
        const auto little = [](quint64 v, int bytes) {
            QByteArray out;
            for (int i = 0; i < bytes; ++i)
                out += char((v >> (8 * i)) & 0xFF);
            return out;
        };
        QList<QByteArray> files;
        QByteArray packed;
        for (const auto &[name, data] : entries) {
            files << data;
            packed += data;
        }
        QByteArray header;
        header += char(0x01);                                       // Header
        header += char(0x04);                                       // MainStreamsInfo
        header += char(0x06) + number(0) + number(1);               // PackInfo: at 0, one stream
        header += char(0x09) + number(quint64(packed.size())) + char(0x00);
        header += char(0x07) + QByteArray(1, char(0x0B)) + number(1) + char(0x00);   // one folder, here
        header += number(1) + char(0x01) + char(0x00);              // one coder: Copy
        header += char(0x0C) + number(quint64(packed.size())) + char(0x00);
        header += char(0x08) + QByteArray(1, char(0x0D)) + number(quint64(files.size()));   // a file each
        header += char(0x09);
        for (qsizetype i = 0; i + 1 < files.size(); ++i)
            header += number(quint64(files.at(i).size()));
        header += char(0x0A) + QByteArray(1, char(0x01));           // every CRC-32 given
        for (const QByteArray &file : std::as_const(files))
            header += little(recomp::crc32Of(file), 4);
        header += char(0x00);                                       // SubStreamsInfo's end
        header += char(0x00);                                       // MainStreamsInfo's end
        header += char(0x05) + number(quint64(files.size()));       // FilesInfo
        QByteArray utf16(1, char(0x00));                            // not elsewhere
        for (const auto &[name, data] : entries) {
            for (const QChar c : name)
                utf16 += little(c.unicode(), 2);
            utf16 += QByteArray(2, '\0');
        }
        header += char(0x11) + number(quint64(utf16.size())) + utf16;   // their names
        header += char(0x00);                                       // FilesInfo's end
        header += char(0x00);                                       // Header's end
        const QByteArray next = little(quint64(packed.size()), 8) + little(quint64(header.size()), 8)
                                + little(recomp::crc32Of(header), 4);
        return QByteArray("7z\xBC\xAF\x27\x1C\x00\x04", 8) + little(recomp::crc32Of(next), 4) + next + packed + header;
    }
    // A set's 7z of those files, as writeSetZip() makes its zip.
    static void writeSet7z(const QString &path, const QStringList &names, const QString &changed = QString()) {
        QList<std::pair<QString, QByteArray>> entries;
        for (const QString &name : names)
            entries.append({ name, name == changed ? QByteArray("another dump of it\n") : romData(name) });
        writeFile(path, sevenZip(entries));
    }
    static QStringList fighterFiles() {
        return { "tfu.03", "tf.05", "tf.13m", "tf.15m", "tf.01", "tf.11m", "tfightu.key" };
    }
    static QStringList brawlerFiles() { return { "tb.11f", "tb.7a", "tb.12b", "tb.11c" }; }
    // SF3comp's and Spelunkomp's lists, as the script writes them, of a
    // made-up game each: a CPS-3 one, tstreet3 (parent tstreet), and a
    // CV1000 one, tshoot, its screen turned.
    static void writeSiblingCatalogs(const QString &appRoot) {
        const QJsonObject street{
            { "id", "street" }, { "name", "Test Street III" }, { "set", "tstreet3" }, { "parent", "tstreet" },
            { "setName", "Test Street III (Japan 990101, NO CD)" }, { "board", "cps3" }, { "players", 2 },
            { "display", QJsonArray{ "widescreen" } },
            { "screen", QJsonObject{ { "width", 384 }, { "height", 224 }, { "refresh", 59.599491 } } },
            { "files", QJsonObject{ { "program", romList({ "ts3.u2", "ts3-simm1.0" }) },
                                    { "graphics", romList({ "ts3-simm3.0" }) }, { "sound_program", QJsonArray{} },
                                    { "samples", QJsonArray{} }, { "key", QJsonArray{} } } },
            { "others", QJsonArray{} } };
        const QJsonObject shooter{
            { "id", "shooter" }, { "name", "Test Shooter" }, { "set", "tshoot" }, { "parent", "tshoot" },
            { "setName", "Test Shooter (Japan)" }, { "board", "cv1000" }, { "players", 2 },
            { "buttons", QJsonArray{ "Shot", "Bomb" } },
            { "screen", QJsonObject{ { "width", 320 }, { "height", 240 }, { "refresh", 60.018379 }, { "rotate", 270 } } },
            { "files", QJsonObject{ { "program", romList({ "tshoot_u4" }) }, { "graphics", romList({ "tshoot_u2" }) },
                                    { "sound_program", QJsonArray{} }, { "samples", romList({ "u23", "u24" }) },
                                    { "key", QJsonArray{} } } },
            { "others", QJsonArray{} } };
        writeFile(appRoot + QStringLiteral("/modules/arcade/sf3comp-sets.json"),
                  QJsonDocument(QJsonObject{ { "version", "0.2.0-beta.2" }, { "games", QJsonArray{ street } },
                                             { "leftOut", QJsonObject{} } })
                      .toJson());
        writeFile(appRoot + QStringLiteral("/modules/arcade/spelunkomp-sets.json"),
                  QJsonDocument(QJsonObject{ { "version", "0.7.0-beta.1" }, { "games", QJsonArray{ shooter } },
                                             { "leftOut", QJsonObject{} } })
                      .toJson());
    }
    static QStringList streetFiles() { return { "ts3.u2", "ts3-simm1.0", "ts3-simm3.0" }; }
    static QStringList shooterFiles() { return { "tshoot_u4", "tshoot_u2", "u23", "u24" }; }
    // A row of the app's projects by its id, its pins engines.env's.
    static recomp::Project projectOf(const QString &id) {
        for (const recomp::Project &project :
             recomp::readProjects(QStringLiteral(TESTS_DIR "/../modules/arcade/recomp-projects.json"))) {
            if (project.id == id)
                return project;
        }
        return recomp::Project();
    }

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
	tstreet3) echo '<machine name="tstreet3" sourcefile="capcom/cps3.cpp" cloneof="tstreet" romof="tstreet"><description>Test Street III (Japan 990101, NO CD)</description><year>1999</year><manufacturer>Capcom</manufacturer><display tag="screen" type="raster" rotate="0" width="384" height="224" refresh="59.599491"/><input players="2"/><driver status="good"/></machine>' ;;
	tshoot) echo '<machine name="tshoot" sourcefile="cave/cv1000.cpp"><description>Test Shooter (Japan)</description><year>2005</year><manufacturer>Cave</manufacturer><display tag="screen" type="raster" rotate="270" width="320" height="240" refresh="60.000000"/><input players="2"/><driver status="good"/></machine>' ;;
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

    // The app's projects (modules/arcade/recomp-projects.json), and CPS-2
    // Recomp's row of them, its pins engines.env's.
    static inline const QString kCps2 = QStringLiteral("cps2recomp");
    static QByteArray projectsJson() { return contents(QStringLiteral(TESTS_DIR "/../modules/arcade/recomp-projects.json")); }
    static recomp::Project cps2() {
        return recomp::readProjects(QStringLiteral(TESTS_DIR "/../modules/arcade/recomp-projects.json")).value(0);
    }
    static void writeProjects(const QString &appRoot, const QByteArray &json = projectsJson()) {
        writeFile(appRoot + QStringLiteral("/modules/arcade/recomp-projects.json"), json);
    }
    // The projects with one row's romFormats as given: a version of it that
    // reads only those kinds of set.
    static QByteArray projectsReading(const QString &id, const QStringList &formats) {
        QJsonObject top = QJsonDocument::fromJson(projectsJson()).object();
        QJsonArray rows = top.value(QStringLiteral("projects")).toArray();
        for (qsizetype i = 0; i < rows.size(); ++i) {
            QJsonObject row = rows.at(i).toObject();
            if (row.value(QStringLiteral("id")).toString() == id) {
                row.insert(QStringLiteral("romFormats"), QJsonArray::fromStringList(formats));
                rows.replace(i, row);
            }
        }
        top.insert(QStringLiteral("projects"), rows);
        return QJsonDocument(top).toJson();
    }
    // The version of CPS-2 Recomp engines.env pins, which an installed
    // engine says it is where its files say none: the matches and hosts the
    // tests make up are of it, so that they hold as that version rises.
    static QString cps2Pinned() { return recomp::pin(QStringLiteral("CPS2RECOMP_VERSION")); }
    // The protocol its service lists matches by, as recomp-projects.json has it.
    static int cps2Protocol() { return projectOf(kCps2).onlineProtocol; }
    // An engine's page as recompInfo() has it.
    static bool downloading(const ArcadeBackend &arcade, const QString &id = kCps2) {
        return arcade.recompInfo(id).value(QStringLiteral("downloading")).toBool();
    }
    static bool removing(const ArcadeBackend &arcade, const QString &id = kCps2) {
        return arcade.recompInfo(id).value(QStringLiteral("removing")).toBool();
    }
    static QString message(const ArcadeBackend &arcade, const QString &id = kCps2) {
        return arcade.recompInfo(id).value(QStringLiteral("message")).toString();
    }
    static int progress(const ArcadeBackend &arcade, const QString &id = kCps2) {
        return arcade.recompInfo(id).value(QStringLiteral("progress")).toInt();
    }

    // An app's and a data folder with the stand-in MAME, the projects, the
    // made-up list and the games folder; CPS-2 Recomp installed or not (its
    // launcher where the release puts it, for Linux on x86_64).
    struct Setup {
        QTemporaryDir data;
        QString games;
        QString folder;
        explicit Setup(bool installed) {
            games = data.path() + QStringLiteral("/media/Games/Arcade");
            writeFile(data.path() + QStringLiteral("/bin/mame"), kFakeMame);
            QFile::setPermissions(data.path() + QStringLiteral("/bin/mame"),
                                  QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            writeProjects(data.path());
            writeCheckCatalog(data.path());
            folder = recomp::installFolder(cps2(), data.path());
            if (installed)
                install();
        }
        void install() const {
            placeEngine(data.path(), cps2(), QStringLiteral("linux-x86_64"));
        }
    };
    // An engine as a download puts it: its launcher, and a program per game
    // of its list, but one there already.
    static void placeEngine(const QString &root, const recomp::Project &project, const QString &system) {
        const QString folder = recomp::installFolder(project, root);
        writeFile(recomp::launcherPath(project, folder, system), "a stand-in launcher\n");
        const recomp::Catalog catalog = recomp::readCatalog(root + QStringLiteral("/modules/arcade/") + project.sets);
        for (const recomp::Game &game : catalog.games) {
            const QString program = recomp::programPath(project, folder, system, game.id);
            if (!QFileInfo::exists(program))
                writeFile(program, "a stand-in game\n");
        }
    }
    // The stand-in program as big as a game's (they are packed from 4 MB).
    static QByteArray bigProgram() {
        return kFakeProgram + QByteArray("#") + QByteArray(int(recomp::kPackedLeastBytes), 'x') + "\n";
    }
    // The disk's room as the test has it, till it ends.
    struct Disk {
        std::function<qint64(const QString &)> before = ProgramInstaller::freeSpace;
        explicit Disk(qint64 free) { ProgramInstaller::freeSpace = [free](const QString &) { return free; }; }
        ~Disk() { ProgramInstaller::freeSpace = before; }
    };
    // A backend on a setup, the folder read and MAME's answers in, and
    // each recomp engine's check of its sets done.
    static void readAll(ArcadeBackend &arcade) {
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
        for (const recomp::Project &project : arcade.recompProjects())
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompChecking(project.id), 10000);
    }
    static QStringList ids(const QVariantList &rows, const char *key = "id") {
        QStringList out;
        for (const QVariant &row : rows)
            out << row.toMap().value(QLatin1String(key)).toString();
        return out;
    }

    // A stand-in for a game's program: what it was started with, in
    // RECOMP_LOG; how it goes by RECOMP_MODE: played a second, a set it
    // refuses (exit 1, saying why as the programs do), a crash, waiting
    // until it is asked to close (SIGTERM, which it takes as SDL's quit), or
    // a host's match (net): waiting for a player, as recomp-common's lines
    // say it on stderr, until RECOMP_LOG.on is there, then the match on, and
    // waiting to be asked to close.
    static constexpr const char *kFakeProgram = R"SH(#!/bin/sh
{
	echo "args $*"
	echo "cwd $(pwd)"
	echo "preload ${LD_PRELOAD:-}"
	echo "labels ${SDL_GAMECONTROLLER_USE_BUTTON_LABELS:-}"
	echo "sdl ${SDL3_DYNAMIC_API:-none} ${SDL_VIDEO_DRIVER:-none}"
	echo "audio ${SDL_AUDIO_DRIVER:-none}"
	echo "menu ${RECOMP_MENU_CONFIRM:-none} ${RECOMP_MENU_TABS:-none}"
	echo "pads ${SDL_JOYSTICK_HIDAPI_8BITDO:-none} ${SDL_JOYSTICK_HIDAPI_STEAM:-none}"
} >> "$RECOMP_LOG"
case "$RECOMP_MODE" in
refuse)
	echo "ALSA lib pcm.c:2721:(snd_pcm_open_noupdate) Unknown PCM dmix" >&2
	echo "Test Fighter: the set has no tfu.03 (CRC32 0000abcd)" >&2
	exit 1 ;;
crash)
	kill -SEGV $$ ;;
wait)
	trap 'echo "quit" >> "$RECOMP_LOG"; exit 0' TERM
	while :; do sleep 0.1; done ;;
net)
	trap 'echo "quit" >> "$RECOMP_LOG"; exit 0' TERM
	echo "online: Waiting for a player on UDP 7845" >&2
	while [ ! -e "$RECOMP_LOG.on" ]; do sleep 0.1; done
	echo "online: the match is on" >&2
	while :; do sleep 0.1; done ;;
esac
sleep 1
echo "end" >> "$RECOMP_LOG"
exit 0
)SH";
    static QStringList linesOf(const QString &path) {
        return QString::fromUtf8(contents(path)).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    }
    // A key of the stand-in pad, pressed (1) or let go (0).
    static void key(int fd, int code, int value) {
        struct input_event ev {};
        ev.type = EV_KEY;
        ev.code = quint16(code);
        ev.value = value;
        QVERIFY(::write(fd, &ev, sizeof ev) == ssize_t(sizeof ev));
        struct input_event sync {};
        sync.type = EV_SYN;
        QVERIFY(::write(fd, &sync, sizeof sync) == ssize_t(sizeof sync));
    }

    // The release's archives as the stand-in serves them, by their path, and
    // every request it was sent, whole, in order.
    QHash<QByteArray, QByteArray> m_served;
    // A service's answers that aren't a plain 200, by their path: the status
    // and the body.
    QHash<QByteArray, std::pair<int, QByteArray>> m_answered;
    QList<QByteArray> m_requests;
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

    // An app's folder with the projects and the list of the sets CPS-2
    // Recomp plays: without them nothing of the engine is offered.
    static void writeCatalog(const QString &appRoot) {
        writeProjects(appRoot);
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
        // No catver.ini downloaded, no ArcadeDB asked: a test machine may be
        // on line.
        qputenv("OSDOS_GENRES_URL", "");
        qputenv("OSDOS_ARCADEDB_URL", "");
        // Room enough, whatever the test machine's disk has.
        ProgramInstaller::freeSpace = [](const QString &) { return qint64(1) << 40; };
        connect(&m_server, &QTcpServer::newConnection, this, [this] {
            QTcpSocket *socket = m_server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const QByteArray request = socket->readAll();
                m_requests << request;
                const QByteArray path = request.split(' ').value(1).split('?').first();
                if (m_served.contains(path))
                    socket->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(m_served.value(path).size())
                                  + "\r\nConnection: close\r\n\r\n" + m_served.value(path));
                else if (m_answered.contains(path))
                    socket->write("HTTP/1.1 " + QByteArray::number(m_answered.value(path).first)
                                  + " Stand-in\r\nContent-Type: application/json\r\nContent-Length: "
                                  + QByteArray::number(m_answered.value(path).second.size())
                                  + "\r\nConnection: close\r\n\r\n" + m_answered.value(path).second);
                else
                    socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
            });
        });
        QVERIFY(m_server.listen(QHostAddress::LocalHost));
    }

    // CPS-2 Recomp's row of the projects, its pins engines.env's under its
    // prefix; rows that aren't one left out. Each system's release, as the
    // project names its archives, the SHA-256 engines.env pins for each, and
    // where the programs are once it is in: beside the launcher, or in
    // macOS's app; none on the BSDs.
    void systems() {
        QString error;
        const QList<recomp::Project> projects =
            recomp::readProjects(QStringLiteral(TESTS_DIR "/../modules/arcade/recomp-projects.json"), &error);
        QCOMPARE(error, QString());
        QStringList order;
        for (const recomp::Project &project : projects)
            order << project.id;
        QCOMPARE(order, QStringList({ "cps2recomp", "sf3comp", "spelunkomp", "neogecomp", "tadprograms" }));
        const recomp::Project p = projects.first();
        QCOMPARE(p.id, QStringLiteral("cps2recomp"));
        QCOMPARE(p.name, QStringLiteral("CPS-2 Recomp"));
        QCOMPARE(p.repo, QStringLiteral("tmcleroy/cps2recomp"));
        QCOMPARE(p.pins, QStringLiteral("CPS2RECOMP"));
        QCOMPARE(p.romOption, QStringLiteral("--rom"));
        QCOMPARE(p.sets, QStringLiteral("recomp-sets.json"));
        QCOMPARE(p.online, QStringLiteral("https://cps2recomp-online.tmcleroy.workers.dev"));
        QCOMPARE(p.lanPort, 7845);
        QCOMPARE(p.lanHost, QStringList({ "--host", "{port}", "--net-service", "off" }));
        QCOMPARE(p.lanJoin, QStringList({ "--join", "{address}:{port}", "--net-service", "off" }));
        QCOMPARE(p.lanWatch, QStringList({ "--watch", "{address}:{port}", "--net-service", "off" }));
        QVERIFY(!p.prereleases);
        // Its programs read a set's zip, 7z or folder (2.2.0's
        // machine/romset.cpp, through recomp-common's archive.h), and keep
        // their settings and the game's EEPROM where they are told to (its
        // launcher's options).
        QVERIFY(p.readsEveryFormat());
        QCOMPARE(p.dataArgs, QStringList({ "--eeprom", "{data}/saves/eeprom.bin", "--settings", "{data}/settings.ini" }));
        QCOMPARE(p.dataFolders, QStringList({ "saves" }));
        // Rows that aren't one: an id another engine's or a list's, a sets
        // file that is a path, a prefix engines.env pins no version under, a
        // kind of set no program reads or none at all, a folder for what it
        // keeps that would be out of the game's; and a file that isn't there.
        QTemporaryDir dir;
        const QString bad = dir.path() + QStringLiteral("/projects.json");
        const auto row = [](const char *id, const char *pins, const char *sets, const QJsonObject &more = {}) {
            QJsonObject o{ { "id", id }, { "name", "A Recomp" }, { "repo", "example/recomp" }, { "pins", pins },
                           { "archive", "ARecomp" }, { "app", "A Recomp" }, { "launcher", "a-launcher" },
                           { "sets", sets } };
            for (auto it = more.constBegin(); it != more.constEnd(); ++it)
                o.insert(it.key(), it.value());
            return o;
        };
        writeFile(bad, QJsonDocument(QJsonObject{ { "projects", QJsonArray{
                                                        row("mame", "CPS2RECOMP", "a.json"),
                                                        row("tadrecomp", "CPS2RECOMP", "a.json"),
                                                        row("favorites", "CPS2RECOMP", "a.json"),
                                                        row("arecomp", "CPS2RECOMP", "../a.json"),
                                                        row("brecomp", "NOSUCHPROJECT", "b.json"),
                                                        row("drecomp", "CPS2RECOMP", "d.json",
                                                            { { "romFormats", QJsonArray{ "zip", "rar" } } }),
                                                        row("erecomp", "CPS2RECOMP", "e.json",
                                                            { { "romFormats", QJsonArray{} } }),
                                                        row("frecomp", "CPS2RECOMP", "f.json",
                                                            { { "dataFolders", QJsonArray{ "../saves" } } }),
                                                        row("grecomp", "CPS2RECOMP", "g.json",
                                                            { { "dataFolders", QJsonArray{ "/saves" } } }),
                                                        row("crecomp", "CPS2RECOMP", "c.json") } } })
                           .toJson());
        const QList<recomp::Project> left = recomp::readProjects(bad, &error);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left.first().id, QStringLiteral("crecomp"));
        QCOMPARE(left.first().romOption, QStringLiteral("--rom"));   // unsaid: --rom
        QCOMPARE(left.first().version, p.version);                    // the prefix's pins
        // Unsaid: every kind of set read, and nothing kept between games.
        QVERIFY(left.first().readsEveryFormat());
        QCOMPARE(left.first().dataArgs, QStringList());
        QCOMPARE(left.first().dataFolders, QStringList());
        QVERIFY(recomp::readProjects(dir.path() + QStringLiteral("/none.json"), &error).isEmpty());
        QVERIFY(!error.isEmpty());

        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("arm64")), QStringLiteral("linux-arm64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("x86_64")), QStringLiteral("linux-x86_64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("windows"), QStringLiteral("x86_64")), QStringLiteral("windows-x64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("macos"), QStringLiteral("arm64")), QStringLiteral("macos"));
        QCOMPARE(recomp::systemOf(QStringLiteral("macos"), QStringLiteral("x86_64")), QStringLiteral("macos"));
        QCOMPARE(recomp::systemOf(QStringLiteral("windows"), QStringLiteral("arm64")), QString());
        QCOMPARE(recomp::systemOf(QStringLiteral("linux"), QStringLiteral("arm")), QString());
        QCOMPARE(recomp::systemOf(QStringLiteral("freebsd"), QStringLiteral("x86_64")), QStringLiteral("freebsd-amd64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("openbsd"), QStringLiteral("x86_64")), QStringLiteral("openbsd-amd64"));
        QCOMPARE(recomp::systemOf(QStringLiteral("openbsd"), QStringLiteral("arm64")), QString());
        // No BSD archive pinned for CPS-2 Recomp: its package's own build.
        QVERIFY(recomp::unavailableReason(cps2(), QStringLiteral("freebsd"), QStringLiteral("x86_64")).contains(QStringLiteral("BSD")));
        QVERIFY(recomp::unavailableReason(cps2(), QStringLiteral("openbsd"), QStringLiteral("arm64")).contains(QStringLiteral("OpenBSD")));
        QCOMPARE(recomp::unavailableReason(cps2(), QStringLiteral("linux"), QStringLiteral("arm64")), QString());
        // A release without one system's archive, engines.env pinning no
        // SHA-256 for it: not offered there, and never downloaded unchecked.
        recomp::Project withoutArm = cps2();
        withoutArm.sha256[QStringLiteral("linux-arm64")].clear();
        QCOMPARE(recomp::unavailableReason(withoutArm, QStringLiteral("linux"), QStringLiteral("arm64")),
                 QStringLiteral("CPS-2 Recomp %1 has no release for this system").arg(cps2().version));
        QCOMPARE(recomp::unavailableReason(withoutArm, QStringLiteral("linux"), QStringLiteral("x86_64")), QString());
        QVERIFY(!ProgramInstaller::recomp(withoutArm, QStringLiteral("/data"), QStringLiteral("linux-arm64")).available);
        QVERIFY(ProgramInstaller::recomp(withoutArm, QStringLiteral("/data"), QStringLiteral("linux-x86_64")).available);
        // The BSD packages' own build of its programs: a program per game
        // in <prefix>/lib/osdos/<its id>, their licences and SOURCE.txt in
        // <prefix>/share/osdos/<its id>.
        QCOMPARE(recomp::packagedFolder(cps2(), QStringLiteral("/usr/local/lib/osdos")),
                 QStringLiteral("/usr/local/lib/osdos/cps2recomp"));
        QCOMPARE(recomp::packagedNotices(cps2(), QStringLiteral("/usr/local/share/osdos")),
                 QStringLiteral("/usr/local/share/osdos/cps2recomp"));
        QCOMPARE(recomp::packagedVersion(cps2(), QStringLiteral("/nonexistent")), QString());
        QCOMPARE(recomp::packagedOnlineVersion(cps2(), QStringLiteral("/nonexistent")), QString());

        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("linux-arm64")), QStringLiteral("CPS2Recomp-linux-arm64.tar.gz"));
        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("linux-x86_64")), QStringLiteral("CPS2Recomp-linux-x86_64.tar.gz"));
        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("windows-x64")), QStringLiteral("CPS2Recomp-windows-x64.zip"));
        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("macos")), QStringLiteral("CPS2Recomp-macOS.zip"));
        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("freebsd-amd64")), QStringLiteral("CPS2Recomp-freebsd-amd64.tar.gz"));
        QCOMPARE(recomp::archiveName(cps2(), QStringLiteral("openbsd-amd64")), QStringLiteral("CPS2Recomp-openbsd-amd64.tar.gz"));
        QCOMPARE(recomp::archiveName(cps2(), QString()), QString());
        QCOMPARE(recomp::archiveUrl(cps2(), QStringLiteral("linux-arm64")).toString(),
                 QStringLiteral("https://github.com/tmcleroy/cps2recomp/releases/download/v%1/CPS2Recomp-linux-arm64.tar.gz")
                     .arg(cps2().version));
        QVERIFY(recomp::archiveUrl(cps2(), QString()).isEmpty());
        // The SHA-256 pinned beside the version, a system each, under the
        // project's prefix in engines.env.
        QFile env(QStringLiteral(TESTS_DIR "/../scripts/engines.env"));
        QVERIFY(env.open(QIODevice::ReadOnly));
        QHash<QString, QString> pinned;
        for (const QByteArray &line : env.readAll().split('\n')) {
            const qsizetype equals = line.indexOf('=');
            if (line.startsWith("CPS2RECOMP_") && equals > 0)
                pinned.insert(QString::fromLatin1(line.left(equals)), QString::fromLatin1(line.mid(equals + 1)));
        }
        QCOMPARE(p.version, pinned.value(QStringLiteral("CPS2RECOMP_VERSION")));
        QCOMPARE(recomp::pin(QStringLiteral("CPS2RECOMP_VERSION")), p.version);
        QCOMPARE(recomp::sha256Of(p, QStringLiteral("linux-arm64")), pinned.value(QStringLiteral("CPS2RECOMP_LINUX_ARM64_SHA256")));
        QCOMPARE(recomp::sha256Of(p, QStringLiteral("linux-x86_64")), pinned.value(QStringLiteral("CPS2RECOMP_LINUX_X86_64_SHA256")));
        QCOMPARE(recomp::sha256Of(p, QStringLiteral("windows-x64")), pinned.value(QStringLiteral("CPS2RECOMP_WINDOWS_X64_SHA256")));
        QCOMPARE(recomp::sha256Of(p, QStringLiteral("macos")), pinned.value(QStringLiteral("CPS2RECOMP_MACOS_SHA256")));
        for (const QString &system : { QStringLiteral("linux-arm64"), QStringLiteral("linux-x86_64"),
                                       QStringLiteral("windows-x64"), QStringLiteral("macos") })
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(cps2(), system)).hasMatch(),
                     qPrintable(system));

        const QString folder = recomp::installFolder(cps2(), QStringLiteral("/data"));
        QCOMPARE(folder, QStringLiteral("/data/arcade/cps2recomp"));
        QCOMPARE(recomp::programPath(cps2(), folder, QStringLiteral("linux-arm64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2"));
        QCOMPARE(recomp::programPath(cps2(), folder, QStringLiteral("linux-x86_64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2"));
        QCOMPARE(recomp::programPath(cps2(), folder, QStringLiteral("windows-x64"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/sfa2.exe"));
        QCOMPARE(recomp::programPath(cps2(), folder, QStringLiteral("macos"), QStringLiteral("sfa2")),
                 QStringLiteral("/data/arcade/cps2recomp/CPS-2 Recomp.app/Contents/MacOS/sfa2"));
        QCOMPARE(recomp::launcherPath(cps2(), folder, QStringLiteral("windows-x64")),
                 QStringLiteral("/data/arcade/cps2recomp/cps2recomp-launcher.exe"));
        QCOMPARE(recomp::archiveProgram(cps2(), QStringLiteral("linux-arm64")), QStringLiteral("cps2recomp-launcher"));
        QCOMPARE(recomp::archiveProgram(cps2(), QStringLiteral("windows-x64")), QStringLiteral("cps2recomp-launcher.exe"));
        QCOMPARE(recomp::archiveProgram(cps2(), QStringLiteral("macos")),
                 QStringLiteral("CPS-2 Recomp.app/Contents/MacOS/cps2recomp-launcher"));
        QCOMPARE(recomp::archiveProgram(cps2(), QString()), QString());

        // The installer's source for each: the user's folder, portable.txt
        // and the copies of sets kept, portable.txt made.
        const ProgramInstaller::Source source = ProgramInstaller::recomp(cps2(), QStringLiteral("/data"), QStringLiteral("macos"));
        QVERIFY(source.available);
        QCOMPARE(source.target, folder);
        QCOMPARE(source.keep, QStringList({ "user", "portable.txt", "sets" }));
        QCOMPARE(source.touch, QStringList({ "portable.txt" }));
        QCOMPARE(source.sha256, recomp::sha256Of(cps2(), QStringLiteral("macos")));
        QVERIFY(!ProgramInstaller::recomp(cps2(), QStringLiteral("/data"), QString()).available);
    }

    // SF3comp's and Spelunkomp's rows, as the app has them: their
    // repositories, archives, programs' places, the option each takes a set
    // by (Spelunkomp's --roms), their online services and LAN arguments
    // (neither has a way to watch), their pre-releases taken, and the pins
    // engines.env has under their prefixes. SF3comp's release has no
    // archive for Linux on arm64, its SHA-256 pinned empty: not offered on
    // a Raspberry Pi, and never downloaded there. Each one's list of sets,
    // as the app ships it: of the version pinned, its games, their sets,
    // boards' pictures and rates, and Spelunkomp's turned screens.
    void siblings() {
        QHash<QString, QString> pinned;
        QFile env(QStringLiteral(TESTS_DIR "/../scripts/engines.env"));
        QVERIFY(env.open(QIODevice::ReadOnly));
        for (const QByteArray &line : env.readAll().split('\n')) {
            const qsizetype equals = line.indexOf('=');
            if (equals > 0 && !line.startsWith('#'))
                pinned.insert(QString::fromLatin1(line.left(equals)), QString::fromLatin1(line.mid(equals + 1)));
        }
        const QStringList systems{ "linux-arm64", "linux-x86_64", "windows-x64", "macos" };
        const QStringList keys{ "LINUX_ARM64", "LINUX_X86_64", "WINDOWS_X64", "MACOS" };

        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        QCOMPARE(sf3.name, QStringLiteral("SF3comp"));
        QCOMPARE(sf3.license, QStringLiteral("GPL-3.0"));
        QCOMPARE(sf3.repo, QStringLiteral("tmcleroy/sf3comp"));
        QCOMPARE(sf3.pins, QStringLiteral("SF3COMP"));
        QCOMPARE(sf3.archive, QStringLiteral("SF3comp"));
        QCOMPARE(sf3.app, QStringLiteral("SF3comp"));
        QCOMPARE(sf3.launcher, QStringLiteral("sf3comp-launcher"));
        QCOMPARE(sf3.romOption, QStringLiteral("--rom"));
        QCOMPARE(sf3.sets, QStringLiteral("sf3comp-sets.json"));
        QCOMPARE(sf3.online, QStringLiteral("https://sf3comp-online.tmcleroy.workers.dev"));
        QCOMPARE(sf3.lanPort, 7845);
        QCOMPARE(sf3.lanHost, QStringList({ "--host", "{port}", "--net-service", "off" }));
        QCOMPARE(sf3.lanJoin, QStringList({ "--join", "{address}:{port}", "--net-service", "off" }));
        QCOMPARE(sf3.lanWatch, QStringList());
        QVERIFY(sf3.prereleases);
        // 0.3.0-beta.1 reads a set's zip, 7z or folder as CPS-2 Recomp does;
        // its options for what it keeps CPS-2 Recomp's.
        QVERIFY(sf3.readsEveryFormat());
        QCOMPARE(sf3.dataArgs, QStringList({ "--eeprom", "{data}/saves/eeprom.bin", "--settings", "{data}/settings.ini" }));
        QCOMPARE(sf3.dataFolders, QStringList({ "saves" }));

        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        QCOMPARE(cave.name, QStringLiteral("Spelunkomp"));
        QCOMPARE(cave.license, QStringLiteral("GPL-3.0"));
        QCOMPARE(cave.repo, QStringLiteral("tmcleroy/spelunkomp"));
        QCOMPARE(cave.pins, QStringLiteral("SPELUNKOMP"));
        QCOMPARE(cave.archive, QStringLiteral("Spelunkomp"));
        QCOMPARE(cave.app, QStringLiteral("Spelunkomp"));
        QCOMPARE(cave.launcher, QStringLiteral("spelunkomp-launcher"));
        QCOMPARE(cave.romOption, QStringLiteral("--roms"));
        QCOMPARE(cave.sets, QStringLiteral("spelunkomp-sets.json"));
        QCOMPARE(cave.online, QStringLiteral("https://spelunkomp-online.tmcleroy.workers.dev"));
        QCOMPARE(cave.lanPort, 7845);
        QCOMPARE(cave.lanHost, QStringList({ "--host", "{port}", "--net-service", "off" }));
        QCOMPARE(cave.lanJoin, QStringList({ "--join", "{address}:{port}", "--net-service", "off" }));
        QCOMPARE(cave.lanWatch, QStringList());
        QVERIFY(cave.prereleases);
        // Every kind; its settings and its saves (high scores, save states)
        // in the folders it is given.
        QVERIFY(cave.readsEveryFormat());
        QCOMPARE(cave.dataArgs, QStringList({ "--settings", "{data}/settings.ini", "--saves", "{data}/saves" }));
        QCOMPARE(cave.dataFolders, QStringList({ "saves" }));

        const recomp::Project neo = projectOf(QStringLiteral("neogecomp"));
        QCOMPARE(neo.name, QStringLiteral("Neogecomp"));
        QCOMPARE(neo.license, QStringLiteral("GPL-3.0"));
        QCOMPARE(neo.repo, QStringLiteral("tmcleroy/neogecomp"));
        QCOMPARE(neo.pins, QStringLiteral("NEOGECOMP"));
        QCOMPARE(neo.archive, QStringLiteral("Neogecomp"));
        QCOMPARE(neo.app, QStringLiteral("Neogecomp"));
        QCOMPARE(neo.launcher, QStringLiteral("neogecomp-launcher"));
        QCOMPARE(neo.romOption, QStringLiteral("--roms"));
        QCOMPARE(neo.sets, QStringLiteral("neogecomp-sets.json"));
        QCOMPARE(neo.online, QStringLiteral("https://neogecomp-online.tmcleroy.workers.dev"));
        QCOMPARE(neo.lanPort, 7845);
        QCOMPARE(neo.lanHost, QStringList({ "--host", "{port}", "--net-service", "off" }));
        QCOMPARE(neo.lanJoin, QStringList({ "--join", "{address}:{port}", "--net-service", "off" }));
        QCOMPARE(neo.lanWatch, QStringList({ "--watch", "{address}:{port}", "--net-service", "off" }));
        QVERIFY(neo.prereleases);
        // Every kind, as Spelunkomp; the same options for what it keeps.
        QVERIFY(neo.readsEveryFormat());
        QCOMPARE(neo.dataArgs, QStringList({ "--settings", "{data}/settings.ini", "--saves", "{data}/saves" }));
        QCOMPARE(neo.dataFolders, QStringList({ "saves" }));

        for (const recomp::Project &p : { sf3, cave, neo }) {
            QCOMPARE(p.version, pinned.value(p.pins + QStringLiteral("_VERSION")));
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9]+(\\.[0-9]+)+(-[0-9A-Za-z.]+)?$")).match(p.version).hasMatch(),
                     qPrintable(p.version));
            for (qsizetype i = 0; i < systems.size(); ++i) {
                const QString key = p.pins + QLatin1Char('_') + keys.at(i) + QStringLiteral("_SHA256");
                QVERIFY2(pinned.contains(key), qPrintable(key));
                QCOMPARE(recomp::sha256Of(p, systems.at(i)), pinned.value(key));
            }
            const QString folder = recomp::installFolder(p, QStringLiteral("/data"));
            QCOMPARE(folder, QStringLiteral("/data/arcade/") + p.id);
            QCOMPARE(recomp::archiveUrl(p, QStringLiteral("macos")).toString(),
                     QStringLiteral("https://github.com/tmcleroy/%1/releases/download/v%2/%3-macOS.zip")
                         .arg(p.id, p.version, p.archive));
            QCOMPARE(recomp::archiveName(p, QStringLiteral("windows-x64")), p.archive + QStringLiteral("-windows-x64.zip"));
            QCOMPARE(recomp::programPath(p, folder, QStringLiteral("linux-x86_64"), QStringLiteral("game")),
                     folder + QStringLiteral("/game"));
            QCOMPARE(recomp::programPath(p, folder, QStringLiteral("windows-x64"), QStringLiteral("game")),
                     folder + QStringLiteral("/game.exe"));
            QCOMPARE(recomp::programPath(p, folder, QStringLiteral("macos"), QStringLiteral("game")),
                     QStringLiteral("%1/%2.app/Contents/MacOS/game").arg(folder, p.app));
            QCOMPARE(recomp::archiveProgram(p, QStringLiteral("linux-x86_64")), p.launcher);
            QCOMPARE(recomp::archiveProgram(p, QStringLiteral("macos")),
                     QStringLiteral("%1.app/Contents/MacOS/%2").arg(p.app, p.launcher));
            // On the BSDs: no release, and no package of OSD/OS's brings it.
            QVERIFY(!recomp::unavailableReason(p, QStringLiteral("freebsd"), QStringLiteral("x86_64")).isEmpty());
        }
        // SF3comp: no archive for Linux on arm64, pinned empty; the rest.
        QCOMPARE(pinned.value(QStringLiteral("SF3COMP_LINUX_ARM64_SHA256")), QString());
        QCOMPARE(recomp::unavailableReason(sf3, QStringLiteral("linux"), QStringLiteral("arm64")),
                 QStringLiteral("SF3comp %1 has no release for this system").arg(sf3.version));
        QVERIFY(!ProgramInstaller::recomp(sf3, QStringLiteral("/data"), QStringLiteral("linux-arm64")).available);
        for (const QString &system : { QStringLiteral("linux-x86_64"), QStringLiteral("windows-x64"), QStringLiteral("macos") }) {
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(sf3, system)).hasMatch(),
                     qPrintable(system));
            QVERIFY(ProgramInstaller::recomp(sf3, QStringLiteral("/data"), system).available);
        }
        QCOMPARE(recomp::unavailableReason(sf3, QStringLiteral("linux"), QStringLiteral("x86_64")), QString());
        QCOMPARE(recomp::unavailableReason(sf3, QStringLiteral("windows"), QStringLiteral("x86_64")), QString());
        QCOMPARE(recomp::unavailableReason(sf3, QStringLiteral("macos"), QStringLiteral("arm64")), QString());
        // Spelunkomp: all four.
        for (const QString &system : systems) {
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(cave, system)).hasMatch(),
                     qPrintable(system));
            QVERIFY(ProgramInstaller::recomp(cave, QStringLiteral("/data"), system).available);
        }
        QCOMPARE(recomp::unavailableReason(cave, QStringLiteral("linux"), QStringLiteral("arm64")), QString());
        // Neogecomp: all four too.
        for (const QString &system : systems) {
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(neo, system)).hasMatch(),
                     qPrintable(system));
            QVERIFY(ProgramInstaller::recomp(neo, QStringLiteral("/data"), system).available);
        }

        // Their lists of sets, as the app ships them.
        QString error;
        const recomp::Catalog sf3Sets =
            recomp::readCatalog(QStringLiteral(TESTS_DIR "/../modules/arcade/") + sf3.sets, &error);
        QCOMPARE(error, QString());
        QCOMPARE(sf3Sets.version, sf3.version);
        // (The games a raise of the version may add to; these stay.)
        for (const char *set : { "sfiiin", "sfiii2n", "sfiii3nr1", "sfiii3n" })
            QVERIFY2(sf3Sets.gameOf(QLatin1String(set)), set);
        for (const recomp::Game &game : sf3Sets.games)
            QVERIFY2(!game.own.program.isEmpty() && !game.graphics.isEmpty() && game.own.key.isEmpty(), qPrintable(game.id));
        const recomp::Game *third = sf3Sets.gameOf(QStringLiteral("sfiii3nr1"));
        QVERIFY(third);
        QCOMPARE(third->id, QStringLiteral("sfiii3"));
        QCOMPARE(third->parents, QStringList{ QStringLiteral("sfiii3") });
        QVERIFY(third->own.key.isEmpty());
        QVERIFY(!third->cps1);
        QCOMPARE(third->width, 384);
        QCOMPARE(third->height, 224);
        QCOMPARE(third->refresh, 59.599491);
        QCOMPARE(third->rotate, 0);
        QCOMPARE(third->display, QStringList({ "widescreen" }));

        const recomp::Catalog caveSets =
            recomp::readCatalog(QStringLiteral(TESTS_DIR "/../modules/arcade/") + cave.sets, &error);
        QCOMPARE(error, QString());
        QCOMPARE(caveSets.version, cave.version);
        QVERIFY(caveSets.games.size() >= 30);
        QCOMPARE(caveSets.bySet.size(), caveSets.games.size());
        for (const recomp::Game &game : caveSets.games)
            QVERIFY2(!game.own.program.isEmpty() && !game.graphics.isEmpty() && game.refresh > 0, qPrintable(game.id));
        const recomp::Game *ketsui = caveSets.gameOf(QStringLiteral("ket"));
        QVERIFY(ketsui);
        QCOMPARE(ketsui->width, 448);
        QCOMPARE(ketsui->height, 224);
        QCOMPARE(ketsui->refresh, 59.185606);
        QCOMPARE(ketsui->rotate, 270);
        const recomp::Game *katana = caveSets.gameOf(QStringLiteral("akatana"));
        QVERIFY(katana);
        QCOMPARE(katana->width, 320);
        QCOMPARE(katana->height, 240);
        QCOMPARE(katana->refresh, 60.018379);
        QCOMPARE(katana->rotate, 0);
        const recomp::Game *mazinger = caveSets.gameOf(QStringLiteral("mazinger"));
        QVERIFY(mazinger);
        QCOMPARE(mazinger->width, 384);
        QCOMPARE(mazinger->refresh, 57.444853);
        QCOMPARE(mazinger->rotate, 90);
        const recomp::Game *clone = caveSets.gameOf(QStringLiteral("ddpdfk10"));
        QVERIFY(clone);
        QCOMPARE(clone->parents, QStringList{ QStringLiteral("ddpdfk") });
        QCOMPARE(clone->own.program.size(), 1);
        QCOMPARE(clone->own.program.first().name, QStringLiteral("ddpdfk10_u4"));
        QCOMPARE(clone->graphics.first().name, QStringLiteral("ddpdfk10_u2"));

        const recomp::Catalog neoSets =
            recomp::readCatalog(QStringLiteral(TESTS_DIR "/../modules/arcade/") + neo.sets, &error);
        QCOMPARE(error, QString());
        QCOMPARE(neoSets.version, neo.version);
        QVERIFY(neoSets.games.size() >= 40);
        for (const recomp::Game &game : neoSets.games) {
            QVERIFY2(!game.own.program.isEmpty() && !game.graphics.isEmpty() && game.width == 320 && game.height == 224,
                     qPrintable(game.id));
            QCOMPARE(game.refresh, 59.185606);
        }
        // A hack in a set of its own beside the game it is made of, and a
        // retranslation whose files have the original's CRC-32.
        QCOMPARE(neoSets.gameOf(QStringLiteral("kof94"))->parents, QStringList{ QStringLiteral("neogeo") });
        const recomp::Game *hack = neoSets.gameOf(QStringLiteral("kof94te"));
        QVERIFY(hack);
        QCOMPARE(hack->parents, QStringList({ QStringLiteral("kof94"), QStringLiteral("neogeo") }));
        QVERIFY(hack->own.program.first().sha1.isEmpty());
        const recomp::Game *translated = neoSets.gameOf(QStringLiteral("samshomm"));
        QVERIFY(translated);
        QCOMPARE(translated->own.program.first().crc, neoSets.gameOf(QStringLiteral("samsho"))->own.program.first().crc);
        QCOMPARE(translated->own.program.first().sha1, QByteArray("e3650c1334bf1bdadfd9bd5ea573955288a49347"));
    }

    // Where a game keeps what it keeps between games: the folder its
    // project's launcher keeps for it in portable mode, user/<its name> in
    // the engine's own (a name Windows refuses made one it takes, as the
    // launcher makes it there), and its project's options pointing into it,
    // "/" between the parts on every system, with the folders the programs
    // write in but never make.
    void dataFolders() {
        const QString title = QStringLiteral("Street Fighter III: 3rd Strike");
        QCOMPARE(recomp::folderName(title, false), title);
        QCOMPARE(recomp::folderName(title, true), QStringLiteral("Street Fighter III - 3rd Strike"));
        QCOMPARE(recomp::folderName(QStringLiteral("What?<>|*\"/\\ a."), true), QStringLiteral("What a"));
        QCOMPARE(recomp::folderName(QStringLiteral("Tab\there "), true), QStringLiteral("Tabhere"));
        QCOMPARE(recomp::folderName(QStringLiteral("..."), true), QStringLiteral("_"));

        recomp::Game game;
        game.id = QStringLiteral("sfiii3");
        game.name = title;
        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        QCOMPARE(recomp::dataFolder(sf3, QStringLiteral("/data"), game, false),
                 QStringLiteral("/data/arcade/sf3comp/user/Street Fighter III: 3rd Strike"));
        const QString folder = recomp::dataFolder(sf3, QStringLiteral("C:/OSD-OS"), game, true);
        QCOMPARE(folder, QStringLiteral("C:/OSD-OS/arcade/sf3comp/user/Street Fighter III - 3rd Strike"));
        QCOMPARE(recomp::dataArguments(sf3, folder),
                 QStringList({ "--eeprom", folder + "/saves/eeprom.bin", "--settings", folder + "/settings.ini" }));
        QCOMPARE(recomp::dataArguments(cps2(), folder), recomp::dataArguments(sf3, folder));
        QCOMPARE(recomp::dataArguments(cave, folder),
                 QStringList({ "--settings", folder + "/settings.ini", "--saves", folder + "/saves" }));
        QCOMPARE(recomp::dataFolders(cave, folder), QStringList({ folder, folder + "/saves" }));
        // A name that would be a path is made a name; none, its id.
        game.name = QStringLiteral("AC/DC");
        QCOMPARE(recomp::dataFolder(cave, QStringLiteral("/data"), game, false), QStringLiteral("/data/arcade/spelunkomp/user/AC-DC"));
        game.name = QStringLiteral("..");
        QCOMPARE(recomp::dataFolder(cave, QStringLiteral("/data"), game, false), QStringLiteral("/data/arcade/spelunkomp/user/sfiii3"));
        game.name.clear();
        QCOMPARE(recomp::dataFolder(cave, QStringLiteral("/data"), game, false), QStringLiteral("/data/arcade/spelunkomp/user/sfiii3"));
        // A game's folder its launcher has moved into its collection's is
        // played on from there; one still in its first place (or both, one
        // begun anew) stays there, as does one there is none of yet.
        QTemporaryDir data;
        game.name = title;
        const QString user = data.path() + QStringLiteral("/arcade/sf3comp/user/");
        const QString moved = user + QStringLiteral("SF3comp/Games/Street Fighter III - 3rd Strike");
        QCOMPARE(recomp::dataFolder(sf3, data.path(), game, true), user + QStringLiteral("Street Fighter III - 3rd Strike"));
        QVERIFY(QDir().mkpath(moved));
        QCOMPARE(recomp::dataFolder(sf3, data.path(), game, true), moved);
        QVERIFY(QDir().mkpath(user + QStringLiteral("Street Fighter III - 3rd Strike")));
        QCOMPARE(recomp::dataFolder(sf3, data.path(), game, true), user + QStringLiteral("Street Fighter III - 3rd Strike"));
        // A row that says none: nothing given, only the game's folder.
        recomp::Project none = cave;
        none.dataArgs.clear();
        none.dataFolders.clear();
        QCOMPARE(recomp::dataArguments(none, folder), QStringList());
        QCOMPARE(recomp::dataFolders(none, folder), QStringList({ folder }));
    }

    // The players' Game Buttons in a game's settings (the row's "pad"):
    // under [gamepad<n>], each of Button 1 to 8, Coin and Start the row's
    // action names, its input as SDL names it; the rest of the file as it
    // was, its line breaks too. Engine's: what OSD/OS wrote before taken
    // back where it is still as written, the program's own layout back.
    void padButtons() {
        const QStringList fighter{ "lp", "mp", "hp", "lk", "mk", "hk", "", "", "coin", "start" };
        QCOMPARE(cps2().padSettings, QStringLiteral("settings.ini"));
        QCOMPARE(cps2().padActions, fighter);
        QCOMPARE(projectOf(QStringLiteral("sf3comp")).padActions, fighter);
        recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        QCOMPARE(cave.padSettings, QStringLiteral("settings.ini"));
        QCOMPARE(cave.padActions, QStringList({ "b1", "b2", "b3", "b4", "", "", "", "", "coin", "start" }));
        // The players each program reads: recomp-common's four, TAD reComp
        // Programs' six.
        const recomp::Project tad = projectOf(QStringLiteral("tadprograms"));
        QCOMPARE(tad.padActions, QStringList({ "b1", "b2", "b3", "", "", "", "", "", "coin", "start" }));
        QCOMPARE(tad.padPlayers, 6);
        for (const char *id : { "cps2recomp", "sf3comp", "spelunkomp", "neogecomp" })
            QCOMPARE(projectOf(QLatin1String(id)).padPlayers, 4);
        // Spelunkomp's and Neogecomp's training tools on the gamepad, as
        // their programs bind them; none for the others'.
        const QMap<QString, QString> tools{ { "rewind", "lefttrigger" }, { "point_back", "leftshoulder" },
                                            { "point_set", "rightshoulder" }, { "fast_forward", "righttrigger" },
                                            { "point_replay", "rightstick" } };
        QCOMPARE(cave.padTools, tools);
        QCOMPARE(projectOf(QStringLiteral("neogecomp")).padTools, tools);
        QVERIFY(cps2().padTools.isEmpty() && tad.padTools.isEmpty());

        // A keyboard's keys, where the programs read recomp-common's
        // [keyboard<n>] (every row but TAD reComp Programs', whose own
        // [keyboard] has MAME's keys by itself): MAME's, for players 1 to 4,
        // each direction and each of the row's actions, "none" where MAME
        // gives the player none; written whether a player has a pad or not.
        for (const char *id : { "cps2recomp", "sf3comp", "spelunkomp", "neogecomp" })
            QVERIFY2(projectOf(QLatin1String(id)).padKeyboard, id);
        QVERIFY(!tad.padKeyboard);
        recomp::PadWritten keys;
        const QString keyboards = recomp::withPadButtons(QString(), cps2(), {}, {}, {}, &keys);
        QVERIFY2(keyboards.startsWith(QStringLiteral(
                     "[keyboard1]\ncoin = 5\ndown = Down\nhk = X\nhp = Space\nleft = Left\nlk = Left Shift\n"
                     "lp = Left Ctrl\nmk = Z\nmp = Left Alt\nright = Right\nstart = 1\nup = Up\n\n[keyboard2]\n")),
                 qPrintable(keyboards));
        for (const char *line : { "[keyboard2]\ncoin = 6\ndown = F\nhk = none\nhp = Q\nleft = D\nlk = W\nlp = A\n"
                                  "mk = E\nmp = S\nright = G\nstart = 2\nup = R\n",
                                  "\nhp = Return\nleft = J\nlk = none\nlp = Right Ctrl\n", "\nmp = Right Shift\n",
                                  "[keyboard4]\ncoin = 8\ndown = Keypad 2\n", "\nhp = Keypad Enter\n",
                                  "\nlp = Keypad 0\n", "\nmp = Keypad .\n", "\nup = Keypad 8\n" })
            QVERIFY2(keyboards.contains(QLatin1String(line)), line);
        QCOMPARE(keys.keys(), QStringList({ "keyboard1", "keyboard2", "keyboard3", "keyboard4" }));
        QVERIFY(!keyboards.contains(QStringLiteral("[keyboard5]")));
        // Spelunkomp's four buttons: player 1's on Left Ctrl, Left Alt,
        // Space and Left Shift.
        const QString caveKeys = recomp::withPadButtons(QString(), cave, {}, {}, {}, nullptr);
        QVERIFY2(caveKeys.startsWith(QStringLiteral("[keyboard1]\nb1 = Left Ctrl\nb2 = Left Alt\nb3 = Space\n"
                                                    "b4 = Left Shift\ncoin = 5\n")),
                 qPrintable(caveKeys));
        // Again as it is: nothing changes. A row without the keyboard since:
        // OSD/OS's lines taken back, one the player changed left.
        recomp::PadWritten keysAgain;
        QCOMPARE(recomp::withPadButtons(keyboards, cps2(), {}, {}, keys, &keysAgain), keyboards);
        QCOMPARE(keysAgain, keys);
        recomp::Project noKeys = cps2();
        noKeys.padKeyboard = false;
        QString changed = keyboards;
        changed.replace(QStringLiteral("lp = Left Ctrl\n"), QStringLiteral("lp = H\n"));
        const QString keysBack = recomp::withPadButtons(changed, noKeys, {}, {}, keys, nullptr);
        QCOMPARE(keysBack.count(QStringLiteral(" = ")), 1);
        QVERIFY2(keysBack.contains(QStringLiteral("[keyboard1]\nlp = H\n")), qPrintable(keysBack));

        // The pads' sections alone from here on.
        recomp::Project fighters = cps2();
        fighters.padKeyboard = false;
        cave.padKeyboard = false;

        QCOMPARE(recomp::padInputName(QStringLiteral("x")), QStringLiteral("x"));
        QCOMPARE(recomp::padInputName(QStringLiteral("rightshoulder")), QStringLiteral("rightshoulder"));
        QCOMPARE(recomp::padInputName(QStringLiteral("righttrigger+")), QStringLiteral("righttrigger"));
        QCOMPARE(recomp::padInputName(QStringLiteral("lefttrigger+")), QStringLiteral("lefttrigger"));
        QCOMPARE(recomp::padInputName(QStringLiteral("rightx-")), QStringLiteral("none"));
        QCOMPARE(recomp::padInputName(QString()), QStringLiteral("none"));

        // Fighting 6's row (X Y RB over A B RT), its 7 and 8 the left
        // shoulder and trigger, for player 1; player 2 on Engine's.
        const QStringList six{ "x", "y", "rightshoulder", "a", "b", "righttrigger+", "leftshoulder", "lefttrigger+",
                               "back", "start" };
        const QString ini = QStringLiteral("[features]\nwidescreen = 1\n\n[gamepad1]\nlp = a\nppp = leftshoulder\n\n"
                                           "[gamepad2]\nlp = y\n");
        recomp::PadWritten written;
        QString text = recomp::withPadButtons(ini, fighters, { six, {} }, {}, {}, &written);
        QCOMPARE(text, QStringLiteral("[features]\nwidescreen = 1\n\n[gamepad1]\nlp = x\nppp = leftshoulder\n"
                                      "coin = back\nhk = righttrigger\nhp = rightshoulder\nlk = a\nmk = b\nmp = y\n"
                                      "start = start\n\n[gamepad2]\nlp = y\n"));
        QCOMPARE(written.keys(), QStringList({ "gamepad1" }));
        QCOMPARE(written.value("gamepad1").value("hk"), QStringLiteral("righttrigger"));
        QCOMPARE(written.value("gamepad1").size(), 8);
        // Again as it is: nothing changes.
        recomp::PadWritten again;
        QCOMPARE(recomp::withPadButtons(text, fighters, { six, {} }, {}, written, &again), text);
        QCOMPARE(again, written);
        // Engine's since, Medium kick changed in the game's menu: OSD/OS's
        // lines go, the player's stays.
        text.replace(QStringLiteral("mk = b"), QStringLiteral("mk = rightstick"));
        recomp::PadWritten none;
        QCOMPARE(recomp::withPadButtons(text, fighters, { {}, {} }, {}, written, &none),
                 QStringLiteral("[features]\nwidescreen = 1\n\n[gamepad1]\nppp = leftshoulder\nmk = rightstick\n\n"
                                "[gamepad2]\nlp = y\n"));
        QVERIFY(none.isEmpty());

        // Each player's pad by its GUID under [controllers], as SDL writes
        // it, in lower case: a second pad of the same kind "-2", in the
        // players' order; a player without a pad not named, nor one past
        // the fourth.
        const QString kind = QStringLiteral("03000000aaaa0000bbbb000000010000");
        const QString other = QStringLiteral("05000000cccc0000dddd000001000000");
        const QStringList guids{ kind, QString(), kind.toUpper(), other, QStringLiteral("06000000eeee0000ffff000000010000") };
        recomp::PadWritten seats;
        text = recomp::withPadButtons(QStringLiteral("[controllers]\n") + other + QStringLiteral(" = none\n"), fighters, {},
                                      guids, {}, &seats);
        QCOMPARE(text, QStringLiteral("[controllers]\n%1 = 4\n%2 = 1\n%2-2 = 3\n").arg(other, kind));
        QCOMPARE(seats.keys(), QStringList({ "controllers" }));
        QCOMPARE(seats.value("controllers").size(), 3);
        // Player 3's pad gone: OSD/OS's line for it goes; one the player
        // changed in the game's menu since stays.
        recomp::PadWritten fewer;
        QCOMPARE(recomp::withPadButtons(text, fighters, {}, { kind, QString(), QString(), other }, seats, &fewer),
                 QStringLiteral("[controllers]\n%1 = 4\n%2 = 1\n").arg(other, kind));
        QCOMPARE(fewer.value("controllers").size(), 2);
        text.replace(kind + QStringLiteral("-2 = 3"), kind + QStringLiteral("-2 = 2"));
        QCOMPARE(recomp::withPadButtons(text, fighters, {}, { kind, QString(), QString(), other }, seats, nullptr),
                 QStringLiteral("[controllers]\n%1 = 4\n%2 = 1\n%2-2 = 2\n").arg(other, kind));
        // TAD reComp Programs' six: the fifth and sixth players' pads named
        // too (a JAMMA board's two sticks and four pads), and their Game
        // Buttons written. Their program seats a pad not named in the first
        // free seat as it appears, and a named one in its own after it, taken
        // or not: a player left out could share a seat with another.
        const QString fifth = QStringLiteral("06000000eeee0000ffff000000010000");
        const QStringList six_guids{ kind, other, kind, QString(), fifth, other };
        const QStringList three{ "a", "b", "x", "", "", "", "", "", "back", "start" };
        recomp::PadWritten tadSeats;
        text = recomp::withPadButtons(QString(), tad, { {}, {}, {}, {}, three, three }, six_guids, {}, &tadSeats);
        QCOMPARE(text, QStringLiteral("[gamepad5]\nb1 = a\nb2 = b\nb3 = x\ncoin = back\nstart = start\n\n"
                                      "[gamepad6]\nb1 = a\nb2 = b\nb3 = x\ncoin = back\nstart = start\n\n"
                                      "[controllers]\n%1 = 1\n%1-2 = 3\n%2 = 2\n%2-2 = 6\n%3 = 5\n")
                           .arg(kind, other, fifth));
        QCOMPARE(tadSeats.keys(), QStringList({ "controllers", "gamepad5", "gamepad6" }));
        // A row that read fewer players since: what OSD/OS wrote past them
        // taken back as any other line no longer written.
        recomp::Project four = tad;
        four.padPlayers = 4;
        recomp::PadWritten fewerSeats;
        QCOMPARE(recomp::withPadButtons(text, four, { {}, {}, {}, {}, three, three }, six_guids, tadSeats, &fewerSeats),
                 QStringLiteral("[gamepad5]\n\n[gamepad6]\n\n[controllers]\n%1 = 1\n%1-2 = 3\n%2 = 2\n").arg(kind, other));
        QCOMPARE(fewerSeats.keys(), QStringList({ "controllers" }));

        // Spelunkomp's and Neogecomp's training tools: on a player whose
        // Game Buttons take a tool's input, the tool bound to nothing, as
        // its program would fire both. The Saturn layout's Button 3 on the
        // right shoulder and Coin on the left: Set and Back to the practice
        // point. Its Button 6 on the right trigger isn't written (the game
        // has four), so Fast forward stays; Rewind, which the player bound
        // elsewhere, is theirs.
        const QStringList saturn{ "x", "y", "rightshoulder", "a", "b", "righttrigger+", "lefttrigger+", "",
                                  "leftshoulder", "start" };
        recomp::PadWritten practice;
        text = recomp::withPadButtons(QStringLiteral("[gamepad1]\nrewind = dpup\n"), cave, { saturn, three }, {}, {},
                                      &practice);
        QCOMPARE(text, QStringLiteral("[gamepad1]\nrewind = dpup\nb1 = x\nb2 = y\nb3 = rightshoulder\nb4 = a\n"
                                      "coin = leftshoulder\npoint_back = none\npoint_set = none\nstart = start\n\n"
                                      "[gamepad2]\nb1 = a\nb2 = b\nb3 = x\nb4 = none\ncoin = back\nstart = start\n"));
        QCOMPARE(practice.value("gamepad1").value("point_back"), QStringLiteral("none"));
        QVERIFY(!practice.value("gamepad2").contains("point_back"));
        // The launcher's Controllers page writes a line for every action:
        // one where the programs bind the tool counts as none; one the
        // player moved, even onto a Game Button's input, is theirs.
        text.replace(QStringLiteral("rewind = dpup"), QStringLiteral("rewind = x"));
        text.replace(QStringLiteral("[gamepad2]\n"), QStringLiteral("[gamepad2]\npoint_set = rightshoulder\n"));
        recomp::PadWritten moved;
        QString now = recomp::withPadButtons(text, cave, { saturn, saturn }, {}, practice, &moved);
        QVERIFY2(now.contains(QStringLiteral("[gamepad1]\nrewind = x\n")), qPrintable(now));
        QVERIFY2(now.contains(QStringLiteral("[gamepad2]\npoint_set = none\n")), qPrintable(now));
        QVERIFY2(now.contains(QStringLiteral("\npoint_back = none\npoint_set = none\nstart = start\n")), qPrintable(now));
        QCOMPARE(moved.value("gamepad2").value("point_back"), QStringLiteral("none"));
        QVERIFY(!moved.value("gamepad1").contains("rewind"));
        // Again as it is: OSD/OS's own lines don't count as the player's.
        recomp::PadWritten same;
        QCOMPARE(recomp::withPadButtons(now, cave, { saturn, saturn }, {}, moved, &same), now);
        QCOMPARE(same, moved);
        // Neo Geo 4's row since, none of the tools' inputs taken: OSD/OS's
        // lines for them go, the programs' own back; the player's stays.
        const QStringList neogeo4{ "a", "b", "x", "y", "leftshoulder", "rightshoulder", "", "", "back", "start" };
        QString back = recomp::withPadButtons(now, cave, { neogeo4, neogeo4 }, {}, moved, nullptr);
        QVERIFY2(!back.contains(QStringLiteral("point_")), qPrintable(back));
        QVERIFY2(back.contains(QStringLiteral("[gamepad1]\nrewind = x\n")), qPrintable(back));
        // Engine's: nothing written, the tools' lines taken back too.
        back = recomp::withPadButtons(now, cave, { {}, {} }, {}, moved, nullptr);
        QVERIFY2(!back.contains(QStringLiteral("point_")) && !back.contains(QStringLiteral(" = none")), qPrintable(back));
        QVERIFY2(back.contains(QStringLiteral("rewind = x")), qPrintable(back));
        // The fighters' rows have no tools.
        QVERIFY(!recomp::withPadButtons(QString(), fighters, { saturn }, {}, {}, nullptr).contains(QStringLiteral("none")));

        // A file without the section, or none at all; Windows' line breaks.
        const QStringList neogeo{ "a", "b", "x", "y", "leftshoulder", "rightshoulder", "", "", "back", "start" };
        QCOMPARE(recomp::withPadButtons(QString(), cave, { {}, neogeo }, {}, {}, nullptr),
                 QStringLiteral("[gamepad2]\nb1 = a\nb2 = b\nb3 = x\nb4 = y\ncoin = back\nstart = start\n"));
        QCOMPARE(recomp::withPadButtons(QStringLiteral("[features]\r\nscaling = 1\r\n"), cave, { neogeo }, {}, {}, nullptr),
                 QStringLiteral("[features]\r\nscaling = 1\r\n\r\n[gamepad1]\r\nb1 = a\r\nb2 = b\r\nb3 = x\r\n"
                                "b4 = y\r\ncoin = back\r\nstart = start\r\n"));
        // A pad without one of them: none.
        QStringList missing = six;
        missing[5].clear();
        QVERIFY(recomp::withPadButtons(QString(), fighters, { missing }, {}, {}, nullptr).contains(QStringLiteral("hk = none\n")));
        // A row without "pad": the file as it was.
        recomp::Project bare = fighters;
        bare.padSettings.clear();
        bare.padActions.clear();
        QCOMPARE(recomp::withPadButtons(ini, bare, { six }, {}, {}, &written), ini);
        QVERIFY(written.isEmpty());

        // Written into the game's folder, with what was written beside it;
        // Engine's: taken back, and the note gone.
        QTemporaryDir folder;
        const QString settings = folder.path() + QStringLiteral("/settings.ini");
        writeFile(settings, "[features]\nwidescreen = 1\n");
        QString error;
        QVERIFY(recomp::writePadButtons(fighters, folder.path(), { six }, {}, &error));
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QVERIFY(contents(settings).startsWith("[features]\nwidescreen = 1\n\n[gamepad1]\ncoin = back\n"));
        QVERIFY(contents(settings).contains("\nlp = x\n"));
        QVERIFY(QFileInfo::exists(recomp::padWrittenPath(folder.path())));
        QVERIFY(recomp::writePadButtons(fighters, folder.path(), { {} }, {}, &error));
        QCOMPARE(contents(settings), QByteArray("[features]\nwidescreen = 1\n\n[gamepad1]\n"));
        QVERIFY(!QFileInfo::exists(recomp::padWrittenPath(folder.path())));

        // A row's pad that isn't one: more players than OSD/OS has, or
        // none, or a tool that isn't a word of the programs'; no buttons
        // written for it. Unsaid, four players and no tools.
        const QString rows = folder.path() + QStringLiteral("/projects.json");
        const auto padRow = [](const char *id, const QJsonObject &more) {
            QJsonObject pad{ { "settings", "settings.ini" }, { "actions", QJsonArray{ "b1", "b2", "", "", "", "", "", "", "coin", "start" } } };
            for (auto it = more.constBegin(); it != more.constEnd(); ++it)
                pad.insert(it.key(), it.value());
            return QJsonObject{ { "id", id }, { "name", "A Recomp" }, { "repo", "example/recomp" }, { "pins", "CPS2RECOMP" },
                                { "archive", "ARecomp" }, { "app", "A Recomp" }, { "launcher", "a-launcher" },
                                { "sets", QStringLiteral("%1.json").arg(QLatin1String(id)) }, { "pad", pad } };
        };
        writeFile(rows, QJsonDocument(QJsonObject{ { "projects", QJsonArray{
                                                         padRow("arecomp", { { "players", 7 }, { "keyboard", true } }),
                                                         padRow("brecomp", { { "players", 0 } }),
                                                         padRow("crecomp", { { "tools", QJsonObject{ { "rewind", "left trigger" } } } }),
                                                         padRow("drecomp", { { "tools", QJsonObject{ { "Rewind!", "lefttrigger" } } } }),
                                                         padRow("erecomp", {}),
                                                         padRow("frecomp", { { "players", 6 }, { "keyboard", true },
                                                                             { "tools", QJsonObject{ { "rewind", "lefttrigger" } } } }) } } })
                            .toJson());
        for (const char *id : { "arecomp", "brecomp", "crecomp", "drecomp" })
            QTest::ignoreMessage(QtWarningMsg, qPrintable(QStringLiteral("[Arcade] %1: its row's pad isn't one, so the "
                                                                         "players' buttons aren't written for it")
                                                              .arg(QLatin1String(id))));
        const QList<recomp::Project> padRows = recomp::readProjects(rows, &error);
        QCOMPARE(padRows.size(), 6);
        for (int i = 0; i < 4; ++i) {
            QVERIFY2(padRows.at(i).padSettings.isEmpty() && padRows.at(i).padActions.isEmpty()
                         && padRows.at(i).padTools.isEmpty(),
                     qPrintable(padRows.at(i).id));
        }
        QVERIFY(!padRows.at(0).padKeyboard && !padRows.at(4).padKeyboard && padRows.at(5).padKeyboard);
        QCOMPARE(padRows.at(4).padPlayers, 4);
        QVERIFY(padRows.at(4).padTools.isEmpty());
        QCOMPARE(padRows.at(5).padPlayers, 6);
        QCOMPARE(padRows.at(5).padTools, (QMap<QString, QString>{ { "rewind", "lefttrigger" } }));
    }

    // The in-game menu of recomp-common's programs fitted to OSD/OS's
    // controls: confirmed with the right face button where player 1's
    // Select / OK is that one alone, its tabs off the shoulders where a
    // player plays on a JAMMA stick (its Buttons 5 and 6); nothing for
    // programs without the menu, nor over a user's own.
    void menuEnvironment() {
        using Entries = QList<QPair<QString, QString>>;
        const recomp::Project project = cps2();
        QVERIFY(project.menu);
        const QProcessEnvironment none;
        QCOMPARE(recomp::menuEnvironment(project, { "a" }, false, none), Entries());
        QCOMPARE(recomp::menuEnvironment(project, {}, false, none), Entries());
        QCOMPARE(recomp::menuEnvironment(project, { "a", "b" }, false, none), Entries());
        QCOMPARE(recomp::menuEnvironment(project, { "b" }, false, none),
                 Entries({ { "RECOMP_MENU_CONFIRM", "east" } }));
        QCOMPARE(recomp::menuEnvironment(project, { "b", "start" }, true, none),
                 Entries({ { "RECOMP_MENU_CONFIRM", "east" }, { "RECOMP_MENU_TABS", "0" } }));
        QCOMPARE(recomp::menuEnvironment(project, { "a" }, true, none), Entries({ { "RECOMP_MENU_TABS", "0" } }));
        // The user's own.
        QProcessEnvironment own;
        own.insert(QStringLiteral("RECOMP_MENU_CONFIRM"), QStringLiteral("south"));
        own.insert(QStringLiteral("RECOMP_MENU_TABS"), QStringLiteral("1"));
        QCOMPARE(recomp::menuEnvironment(project, { "b" }, true, own), Entries());
        // TAD reComp Programs': no menu.
        const recomp::Project tad = projectOf(QStringLiteral("tadprograms"));
        QVERIFY(!tad.menu);
        QCOMPARE(recomp::menuEnvironment(tad, { "b" }, true, none), Entries());
    }

    // The picture's shape for a run (the row's "shape"): nothing where the
    // screen's pixels are square, the menu's choice standing; where they
    // aren't, the cabinet's or the whole screen's, the one the glass shows
    // nearer the game's shape; Fit to Screen, the whole screen's anywhere.
    void pictureShape() {
        const recomp::Project cps = cps2();
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        const QStringList cabinet{ "--features", "display_shape=0" };
        const QStringList fill{ "--features", "display_shape=2" };
        QCOMPARE(cps.shapeCabinet, cabinet);
        QCOMPARE(cps.shapeFill, fill);
        QCOMPARE(projectOf(QStringLiteral("sf3comp")).shapeCabinet, cabinet);
        QCOMPARE(projectOf(QStringLiteral("sf3comp")).shapeFill, fill);
        // (Spelunkomp's Aspect has no fill: its own, always)
        QVERIFY(cave.shapeCabinet.isEmpty() && cave.shapeFill.isEmpty());
        const double across = 4.0 / 3.0, upright = 3.0 / 4.0, tube = 4.0 / 3.0, wide = 16.0 / 9.0;

        QCOMPARE(recomp::shapeArguments(cps, across, wide, QSize(1920, 1080), false), QStringList());
        QCOMPARE(recomp::shapeArguments(cps, across, tube, QSize(640, 480), false), QStringList());
        QCOMPARE(recomp::shapeArguments(cps, across, 0, QSize(720, 480), false), QStringList());
        QCOMPARE(recomp::shapeArguments(cps, across, tube, QSize(), false), QStringList());
        // A TV's tube at 720 x 480 or 576: a game across fills it, which
        // the glass shows 4:3; one stood up keeps the cabinet's.
        QCOMPARE(recomp::shapeArguments(cps, across, tube, QSize(720, 480), false), fill);
        QCOMPARE(recomp::shapeArguments(cps, across, tube, QSize(720, 576), false), fill);
        QCOMPARE(recomp::shapeArguments(cps, upright, tube, QSize(720, 480), false), cabinet);
        // Game's Own Mode: the board's lines across the screen's columns.
        QCOMPARE(recomp::shapeArguments(cps, across, tube, QSize(1920, 224), false), fill);
        // 16:9 glass at 720 x 480: the cabinet's the nearer.
        QCOMPARE(recomp::shapeArguments(cps, across, wide, QSize(720, 480), false), cabinet);
        // Fit to Screen: the whole screen's anywhere.
        QCOMPARE(recomp::shapeArguments(cps, across, wide, QSize(1920, 1080), true), fill);
        QCOMPARE(recomp::shapeArguments(cps, upright, 0, QSize(), true), fill);
        // A row without one: nothing.
        QCOMPARE(recomp::shapeArguments(cave, across, tube, QSize(720, 480), false), QStringList());
        QCOMPARE(recomp::shapeArguments(cave, across, wide, QSize(1920, 1080), true), QStringList());
    }

    // A vertical game on a monitor on its side (the row's "turn"): the
    // board's picture as it is where the monitor is turned as the game's own
    // was (a 270's top at the right: Turned Left), turned half round where
    // it is turned the other way; none where a row has no arguments for the
    // turn (CPS-2 Recomp's Picture turned has no half turn), a game across
    // on a turned monitor or a row with none at all (SF3comp's).
    void pictureTurn() {
        const recomp::Project cps = cps2();
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        const QStringList onItsSide{ "--features", "display_turn=1" };
        QCOMPARE(cps.turnBoard, onItsSide);
        QVERIFY(cps.turnHalf.isEmpty());
        QCOMPARE(cave.turnBoard, QStringList({ "--features", "screen=1" }));
        QCOMPARE(cave.turnHalf, QStringList({ "--features", "screen=2" }));
        QVERIFY(sf3.turnBoard.isEmpty() && sf3.turnHalf.isEmpty());
        const int right = 90, left = 270;

        // A monitor as it is: nothing, whatever the game.
        QCOMPARE(recomp::turnArguments(cps, 270, 0), std::optional<QStringList>(QStringList()));
        QCOMPARE(recomp::turnArguments(sf3, 0, 0), std::optional<QStringList>(QStringList()));
        QCOMPARE(recomp::turnArguments(cave, 270, left), std::optional<QStringList>(cave.turnBoard));
        QCOMPARE(recomp::turnArguments(cave, 270, right), std::optional<QStringList>(cave.turnHalf));
        // A 90's top at the left: the board's picture on a monitor turned right.
        QCOMPARE(recomp::turnArguments(cave, 90, right), std::optional<QStringList>(cave.turnBoard));
        QCOMPARE(recomp::turnArguments(cave, 90, left), std::optional<QStringList>(cave.turnHalf));
        QCOMPARE(recomp::turnArguments(cps, 270, left), std::optional<QStringList>(onItsSide));
        QVERIFY(!recomp::turnArguments(cps, 270, right));
        QVERIFY(!recomp::turnArguments(cave, 0, left));
        QVERIFY(!recomp::turnArguments(sf3, 0, right));
        QVERIFY(!recomp::turnArguments(sf3, 270, left));
    }

    // Where a program may be told of a 15 kHz arcade monitor on the display
    // output's own mode (recomp::crtArguments()): one with the board's
    // lines, or 240 for a board of fewer, on 1920 columns, within 5 Hz of
    // its rate. And the modes it squeezes its menu and picture on
    // (narrowPixels(), squeezed()).
    void arcadeMonitorModes() {
        const recomp::Project cps = cps2();
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        const recomp::Project neo = projectOf(QStringLiteral("neogecomp"));
        const recomp::Project tad = projectOf(QStringLiteral("tadprograms"));
        const QStringList crt{ "--features", "crt_output=2" };
        const QSize cps2Board(384, 224), neoBoard(320, 224);
        QCOMPARE(recomp::crtArguments(cps, cps2Board, 59.637405, QSize(1920, 240), 59.94), crt);
        QCOMPARE(recomp::crtArguments(neo, neoBoard, 59.185606, QSize(1920, 240), 60), crt);
        QCOMPARE(recomp::crtArguments(cave, QSize(320, 240), 60.018379, QSize(1920, 240), 60), crt);
        // (an unknown rate is taken for the board's)
        QCOMPARE(recomp::crtArguments(cps, cps2Board, 59.637405, QSize(1920, 240), 0), crt);
        for (const auto &[mode, refresh] : { std::pair{ QSize(1920, 288), 50.0 }, { QSize(720, 240), 59.94 },
                                             { QSize(720, 288), 50.0 }, { QSize(320, 240), 60.0 }, { QSize(1920, 240), 50.0 },
                                             { QSize(640, 480), 59.94 }, { QSize(1920, 1080), 60.0 } })
            QVERIFY2(recomp::crtArguments(cps, cps2Board, 59.637405, mode, refresh).isEmpty(),
                     qPrintable(QStringLiteral("%1x%2").arg(mode.width()).arg(mode.height())));
        // A board of more lines than the mode's; a row without the arguments.
        QVERIFY(recomp::crtArguments(cave, QSize(320, 256), 60, QSize(1920, 240), 60).isEmpty());
        QVERIFY(recomp::crtArguments(tad, QSize(256, 224), 59.1, QSize(1920, 240), 60).isEmpty());

        const double tube = 4.0 / 3.0;
        for (const QSize &mode : { QSize(1920, 240), QSize(1920, 288), QSize(720, 240), QSize(720, 288), QSize(1440, 480),
                                   QSize(1440, 576), QSize(1984, 384) }) {
            QVERIFY2(recomp::narrowPixels(tube, mode), qPrintable(QStringLiteral("%1x%2").arg(mode.width()).arg(mode.height())));
            QVERIFY(recomp::squeezed(cave, tube, mode) && recomp::squeezed(neo, tube, mode));
            QVERIFY(!recomp::squeezed(cps, tube, mode) && !recomp::squeezed(tad, tube, mode));
        }
        for (const QSize &mode : { QSize(320, 240), QSize(384, 288), QSize(496, 384), QSize(640, 480), QSize(720, 480),
                                   QSize(720, 576) })
            QVERIFY2(!recomp::narrowPixels(tube, mode), qPrintable(QStringLiteral("%1x%2").arg(mode.width()).arg(mode.height())));
        QVERIFY(!recomp::narrowPixels(16.0 / 9.0, QSize(1920, 1080)));
        QVERIFY(!recomp::narrowPixels(0, QSize()));
    }

    // A picture of more lines than the screen's (the row's "fit"):
    // Spelunkomp's Fill the window, none where it fits, with the screen's
    // lines unknown, or for a row with none (CPS-2 Recomp's and SF3comp's
    // programs fit it themselves). Each row's arcade monitor ("crt"). And
    // every --features of a program's arguments as one, at the first's
    // place, Spelunkomp's programs reading the last alone.
    void pictureFit() {
        const recomp::Project cps = cps2();
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        const QStringList fill{ "--features", "scaling=1" };
        QCOMPARE(cave.fit, fill);
        QVERIFY(cps.fit.isEmpty() && sf3.fit.isEmpty());
        const QStringList crt{ "--features", "crt_output=2" };
        QCOMPARE(cps.crt, crt);
        QCOMPARE(sf3.crt, crt);
        QCOMPARE(cave.crt, crt);
        QCOMPARE(recomp::fitArguments(cave, 320, 240), fill);
        QCOMPARE(recomp::fitArguments(cave, 448, 224), fill);
        QCOMPARE(recomp::fitArguments(cave, 240, 240), QStringList());
        QCOMPARE(recomp::fitArguments(cave, 320, 480), QStringList());
        QCOMPARE(recomp::fitArguments(cave, 320, 0), QStringList());
        QCOMPARE(recomp::fitArguments(cps, 384, 224), QStringList());

        QCOMPARE(recomp::joinFeatures({ "--roms", "a.zip", "--features", "scaling=1", "--fullscreen", "--features",
                                        "crt_output=2", "--features", "screen=1", "--host" }),
                 QStringList({ "--roms", "a.zip", "--features", "scaling=1,crt_output=2,screen=1", "--fullscreen",
                               "--host" }));
        QCOMPARE(recomp::joinFeatures({ "--rom", "a.zip", "--features", "display_shape=0" }),
                 QStringList({ "--rom", "a.zip", "--features", "display_shape=0" }));
        QCOMPARE(recomp::joinFeatures({ "--rom", "a.zip" }), QStringList({ "--rom", "a.zip" }));
        // (a --features last, with no list after it, is left as it is)
        QCOMPARE(recomp::joinFeatures({ "--features", "a=1", "--features" }), QStringList({ "--features", "a=1", "--features" }));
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
        // A pax header whose second record says it is longer than anything:
        // its records passed over, the file keeping its own name.
        const QByteArray records = QByteArray("10 a=bcde\n") + "9223372036854775807 path=elsewhere\n";
        writeFile(archive, gzip(header("PaxHeader", records.size(), 0644, 'x') + padded(records)
                                + tar({ Item{ QStringLiteral("plain.txt"), "plain\n", 0644 } })));
        QCOMPARE(targz::list(archive, &error), QStringList{ QStringLiteral("plain.txt") });
    }

    // Unpacked where the disk is short: the files asked for written gzipped,
    // read back as they were, the archive given back to the disk as it is
    // read; and an archive's size unpacked, which its end says.
    void tarGzPacked() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString archive = dir.path() + QStringLiteral("/a.tar.gz");
        QByteArray program = bigProgram();
        quint32 seed = 1;   // (bytes that don't pack, for an archive of some size)
        for (int i = 0; i < 20 * 1024 * 1024; ++i) {
            seed = seed * 1664525 + 1013904223;
            program += char(seed >> 24);
        }
        const QByteArray whole = tar({ { QStringLiteral("Engine/"), {}, 0755, '5' },
                                       { QStringLiteral("Engine/launcher"), program, 0755 },
                                       { QStringLiteral("Engine/game"), program, 0755 },
                                       { QStringLiteral("Engine/SOURCE.txt"), "source\n", 0644 } });
        writeFile(archive, gzip(whole));
        const qint64 size = QFileInfo(archive).size();
        QCOMPARE(targz::unpackedSize(archive), qint64(whole.size()));
        QCOMPARE(targz::unpackedSize(dir.path() + QStringLiteral("/none")), qint64(-1));
        const QString out = dir.path() + QStringLiteral("/out");
        targz::Options options;
        options.consume = true;
        QStringList asked;
        options.pack = [&](const QString &relative, qint64 bytes, bool executable) {
            asked << QStringLiteral("%1 %2 %3").arg(relative).arg(bytes).arg(executable);
            return relative.endsWith(QLatin1String("/game"));
        };
        QCOMPARE(targz::extract(archive, out, 1 << 30, {}, options), QString());
        QCOMPARE(asked, QStringList({ QStringLiteral("Engine/launcher %1 1").arg(program.size()),
                                      QStringLiteral("Engine/game %1 1").arg(program.size()),
                                      QStringLiteral("Engine/SOURCE.txt 7 0") }));
        QCOMPARE(contents(out + QStringLiteral("/Engine/launcher")), program);
        QVERIFY(!QFileInfo::exists(out + QStringLiteral("/Engine/game")));
        const QString packed = out + QStringLiteral("/Engine/game.gz");
        QCOMPARE(gzfile::unpack(packed, out + QStringLiteral("/Engine/game"), true), QString());
        QCOMPARE(contents(out + QStringLiteral("/Engine/game")), program);
        QVERIFY(QFileInfo(out + QStringLiteral("/Engine/game")).isExecutable());
        QCOMPARE(contents(out + QStringLiteral("/Engine/SOURCE.txt")), QByteArray("source\n"));
        // The same length, its blocks gone where the disk can.
        QCOMPARE(QFileInfo(archive).size(), size);
        struct stat now {};
        QCOMPARE(::stat(QFile::encodeName(archive).constData(), &now), 0);
        if (qint64(now.st_blocks) * 512 >= size)
            qWarning("This disk makes no holes in a file: the archive stayed whole");
        else
            QVERIFY(qint64(now.st_blocks) * 512 <= size / 2);
        // Cut short: refused by its own check, nothing left in its place.
        const QByteArray file = contents(packed);
        writeFile(packed, file.left(file.size() / 2));
        QVERIFY(!gzfile::unpack(packed, out + QStringLiteral("/Engine/other"), true).isEmpty());
        QCOMPARE(QDir(out + QStringLiteral("/Engine")).entryList({ QStringLiteral("other*") }, QDir::Files), QStringList());
    }

    // An engine's programs kept packed (recomp::packProgram(),
    // readyProgram()): there all the same, unpacked as a game starts, the
    // last few played kept, all of them gone as OSD/OS starts again.
    void packedPrograms() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.path() + QStringLiteral("/engine");
        const auto at = [&](const QString &name) { return folder + QLatin1Char('/') + name; };
        const QStringList games{ QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d"),
                                 QStringLiteral("e") };
        for (const QString &name : games + QStringList{ QStringLiteral("launcher") }) {
            writeFile(at(name), bigProgram() + name.toLatin1());
            QFile::setPermissions(at(name), QFile::Permissions(0x7755));
        }
        writeFile(at(QStringLiteral("small")), kFakeProgram);
        QFile::setPermissions(at(QStringLiteral("small")), QFile::Permissions(0x7755));
        writeFile(at(QStringLiteral("shaders.bin")), bigProgram());
        QStringList whole;
        for (const QString &name : games)
            whole << at(name);
        QCOMPARE(recomp::unpackedPrograms(folder, QStringLiteral("launcher")), whole);
        for (const QString &name : games) {
            QCOMPARE(recomp::packProgram(at(name)), QString());
            QVERIFY(!QFileInfo::exists(at(name)));
            QVERIFY(recomp::hasProgram(at(name)));
        }
        QCOMPARE(recomp::unpackedPrograms(folder, QStringLiteral("launcher")), QStringList());
        QVERIFY(!recomp::hasProgram(at(QStringLiteral("f"))));
        QVERIFY(!recomp::readyProgram(at(QStringLiteral("f"))).isEmpty());
        for (const QString &name : games) {
            QCOMPARE(recomp::readyProgram(at(name)), QString());
            QCOMPARE(contents(at(name)), bigProgram() + name.toLatin1());
            QVERIFY(QFileInfo(at(name)).isExecutable());
            QTest::qWait(20);
        }
        const auto unpacked = [&] {
            QStringList there;
            for (const QString &name : games) {
                if (QFileInfo::exists(at(name)))
                    there << name;
            }
            return there;
        };
        QCOMPARE(unpacked(), QStringList({ "b", "c", "d", "e" }));
        // Played again: the last of them, so another goes.
        QCOMPARE(recomp::readyProgram(at(QStringLiteral("b"))), QString());
        QCOMPARE(recomp::readyProgram(at(QStringLiteral("a"))), QString());
        QCOMPARE(unpacked(), QStringList({ "a", "b", "d", "e" }));
        recomp::removeUnpacked(folder);
        QCOMPARE(unpacked(), QStringList());
        QVERIFY(recomp::hasProgram(at(QStringLiteral("a"))));
        QVERIFY(QFileInfo::exists(at(QStringLiteral("launcher"))) && QFileInfo::exists(at(QStringLiteral("small"))));
        // A system whose programs come out of a zip keeps them whole.
        QVERIFY(recomp::packs(QStringLiteral("linux-arm64")) && recomp::packs(QStringLiteral("freebsd-amd64")));
        QVERIFY(!recomp::packs(QStringLiteral("windows-x64")) && !recomp::packs(QStringLiteral("macos")));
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
        // In a folder whose name isn't ASCII, read through QFile as any other.
        const QString named = dir.path() + QStringLiteral("/Oyunlar \u015f\u00fc\u011f\u0131");
        QVERIFY(QDir().mkpath(named));
        writeFile(named + QStringLiteral("/b.zip"), zip(items, dir.path()));
        QCOMPARE(zipfiles::entries(named + QStringLiteral("/b.zip")).size(), 3);
        // A name longer than any path: the table taken as damaged.
        writeFile(archive, zip({ Item{ QString(5000, QLatin1Char('n')), "long\n", 0644 } }, dir.path()));
        QVERIFY(zipfiles::entries(archive, &error).isEmpty());
        QVERIFY(error.endsWith(QStringLiteral("is damaged")));
    }

    // Settings → Arcade → CPS-2 Recomp's download on each system, from a
    // stand-in for the project's release: the archive checked against its
    // SHA-256, unpacked, the folder the launcher is in put in place with an
    // empty portable.txt; a wrong archive leaves nothing; a download again
    // keeps the user's folder and portable.txt, and one that can't move the
    // user's folder keeps the folder before, says so, and the next download
    // carries it in; Remove takes it all away.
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
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        m_served.insert(path, made("2.1.0"));
        QSignalSpy changed(&arcade, &ArcadeBackend::recompChanged);
        const QString folder = recomp::installFolder(cps2(), data.path());

        QVariantMap info = arcade.recompInfo(kCps2);
        QCOMPARE(info.value(QStringLiteral("offered")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("installed")).toBool(), false);
        QCOMPARE(info.value(QStringLiteral("canDownload")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("archive")).toString(), recomp::archiveName(cps2(), system));
        QCOMPARE(info.value(QStringLiteral("pinned")).toString(), cps2().version);

        // A wrong archive: nothing of it in place, nothing left behind.
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), QString(64, QLatin1Char('0')));
        arcade.downloadRecomp(kCps2);
        QVERIFY(downloading(arcade));
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QVERIFY2(message(arcade).contains(QStringLiteral("not the file expected")), qPrintable(message(arcade)));
        QVERIFY(!QFileInfo::exists(folder));
        QCOMPARE(leftovers(data.path()), QStringList());
        QVERIFY(!arcade.recompInstalled(kCps2));

        // The right one.
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        changed.clear();
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QVERIFY(changed.size() >= 2);
        QCOMPARE(progress(arcade), 100);
        const QString game = recomp::programPath(cps2(), folder, system, QStringLiteral("tfight"));
        QCOMPARE(game, folder + programs + QStringLiteral("/tfight") + exe);
        QCOMPARE(contents(game), QByteArray("a stand-in game\n"));
        if (exe.isEmpty())
            QVERIFY(QFileInfo(game).isExecutable());
        QVERIFY(QFileInfo(folder + QStringLiteral("/portable.txt")).isFile());
        QCOMPARE(QFileInfo(folder + QStringLiteral("/portable.txt")).size(), 0);
        QCOMPARE(leftovers(data.path()), QStringList());
        QVERIFY(arcade.recompInstalled(kCps2));
        info = arcade.recompInfo(kCps2);
        QCOMPARE(info.value(QStringLiteral("installed")).toBool(), true);
        QCOMPARE(info.value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
        QCOMPARE(info.value(QStringLiteral("folder")).toString(), folder);

        // The games' settings and saves (its user folder), and portable.txt
        // as the user has it, kept through a download again: a newer one.
        writeFile(folder + QStringLiteral("/user/Test Fighter/settings.ini"), "widescreen=1\n");
        writeFile(folder + QStringLiteral("/portable.txt"), "kept\n");
        m_served.insert(path, made("2.2.0"));
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.0"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(contents(folder + QStringLiteral("/portable.txt")), QByteArray("kept\n"));
        QCOMPARE(leftovers(data.path()), QStringList());

        // Its version read once while where its programs are holds (a
        // second, or until they are looked for anew: a setting, a download
        // or a removal ending), not again for every row or page that asks.
        const QString source = mac ? folder + QStringLiteral("/CPS-2 Recomp.app/Contents/Resources/SOURCE.txt")
                                   : folder + QStringLiteral("/SOURCE.txt");
        const QByteArray sourceText = contents(source);
        QVERIFY(sourceText.contains("/tree/v2.2.0"));
        arcade.setRecompSystem(os, arch);
        QElapsedTimer looked;
        looked.start();
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.0"));
        writeFile(source, "Source: https://example.invalid/cps2recomp/tree/v9.9.9\n");
        const QString kept = arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString();
        if (looked.elapsed() < 900)
            QCOMPARE(kept, QStringLiteral("2.2.0"));
        arcade.setRecompSystem(os, arch);
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("9.9.9"));
        writeFile(source, sourceText);

        // A folder an earlier download set aside and kept, as what of the
        // user's it held could not be moved out of it: its user folder, which
        // the folder in place hasn't, carried into the new one before the
        // folder set aside goes; its portable.txt, which it has, not.
        const QString before = folder + QStringLiteral(".old");
        const auto serve = [&](const QByteArray &version) {
            m_served.insert(path, made(version));
            arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        };
        QVERIFY(QDir(folder + QStringLiteral("/user")).removeRecursively());
        writeFile(before + QStringLiteral("/user/Test Fighter/settings.ini"), "widescreen=1\n");
        writeFile(before + QStringLiteral("/portable.txt"), "set aside\n");
        serve("2.2.1");
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.1"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(contents(folder + QStringLiteral("/portable.txt")), QByteArray("kept\n"));
        QCOMPARE(leftovers(data.path()), QStringList());

        // One it can't be carried out of (the folder in place has a link
        // that leads nowhere where it would go, which rename() puts no
        // folder over): nothing replaced, and the folder set aside kept
        // whole, the message saying where.
        QVERIFY(QDir(folder + QStringLiteral("/user")).removeRecursively());
        writeFile(before + QStringLiteral("/user/Test Fighter/settings.ini"), "widescreen=1\n");
        QVERIFY(QFile::link(folder + QStringLiteral("/nowhere"), folder + QStringLiteral("/user")));
        serve("2.2.2");
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QVERIFY2(message(arcade).contains(before), qPrintable(message(arcade)));
        QVERIFY(!arcade.recompInfo(kCps2).value(QStringLiteral("notice")).toBool());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.1"));
        QCOMPARE(contents(before + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QVERIFY(QFile::remove(folder + QStringLiteral("/user")));
        QCOMPARE(leftovers(data.path()), QStringList({ before }));
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.2"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(leftovers(data.path()), QStringList());

        // The user's folder that can't be moved into the new one (one who
        // may not write in it can't move it to another folder; not so for
        // root, which may): the new one in place all the same, the folder
        // before kept with it, and the user told so and where, as a note;
        // the next download moves it in.
        const QFile::Permissions mode = QFile::permissions(folder + QStringLiteral("/user"));
        QVERIFY(QFile::setPermissions(folder + QStringLiteral("/user"), QFile::ReadOwner | QFile::ExeOwner));
        QFile probe(folder + QStringLiteral("/user/probe"));
        if (probe.open(QIODevice::WriteOnly)) {
            probe.close();
            QVERIFY(probe.remove());
            QVERIFY(QFile::setPermissions(folder + QStringLiteral("/user"), mode));
            qInfo("The user's folder that can't be moved: not checked, as permissions don't hold here");
        } else {
            serve("2.2.3");
            arcade.downloadRecomp(kCps2);
            QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
            QVERIFY2(message(arcade).contains(QStringLiteral("user could not be moved")), qPrintable(message(arcade)));
            QVERIFY2(message(arcade).contains(before), qPrintable(message(arcade)));
            QVERIFY(arcade.recompInfo(kCps2).value(QStringLiteral("notice")).toBool());
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.3"));
            QVERIFY(!QFileInfo::exists(folder + QStringLiteral("/user")));
            QCOMPARE(contents(before + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
            QVERIFY(QFile::setPermissions(before + QStringLiteral("/user"), mode));
            arcade.downloadRecomp(kCps2);
            QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
            QCOMPARE(message(arcade), QString());
            QVERIFY(!arcade.recompInfo(kCps2).value(QStringLiteral("notice")).toBool());
            QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
            QCOMPARE(leftovers(data.path()), QStringList());
        }

        // A folder set aside whose user folder the one in place has too (a
        // game played since made it anew): what the one in place hasn't
        // goes into it, the earlier games' saves kept. A file both have
        // keeps the folder set aside, and nothing is replaced.
        writeFile(before + QStringLiteral("/user/Old Game/save.dat"), "old\n");
        serve("2.2.4");
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.4"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Old Game/save.dat")), QByteArray("old\n"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(leftovers(data.path()), QStringList());
        writeFile(before + QStringLiteral("/user/Test Fighter/settings.ini"), "older\n");
        serve("2.2.5");
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QVERIFY2(message(arcade).contains(before), qPrintable(message(arcade)));
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.2.4"));
        QCOMPARE(contents(before + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("older\n"));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QVERIFY(QDir(before).removeRecursively());

        // Removed: all of it, and nothing of the engine after.
        changed.clear();
        arcade.removeRecomp(kCps2);
        QVERIFY(removing(arcade));
        QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade), 10000);
        QVERIFY(!QFileInfo::exists(folder));
        QVERIFY(!arcade.recompInstalled(kCps2));
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("installed")).toBool(), false);
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QString());
        QVERIFY(changed.size() >= 2);
    }

    // The order of versions a raise goes by (recomp::olderVersion()): the
    // tag's numbers, a pre-release before its release, its words in turn.
    void versionOrder() {
        QVERIFY(recomp::olderVersion(QStringLiteral("2.3.1"), QStringLiteral("2.4.0")));
        QVERIFY(recomp::olderVersion(QStringLiteral("0.9.0-beta.1"), QStringLiteral("0.10.4-beta.1")));
        QVERIFY(recomp::olderVersion(QStringLiteral("0.3.0-beta.1"), QStringLiteral("0.3.0")));
        QVERIFY(recomp::olderVersion(QStringLiteral("0.3.0-beta.1"), QStringLiteral("0.3.0-beta.2")));
        QVERIFY(recomp::olderVersion(QStringLiteral("0.3.0-beta.2"), QStringLiteral("0.3.0-beta.10")));
        QVERIFY(recomp::olderVersion(QStringLiteral("1.0.0-alpha"), QStringLiteral("1.0.0-beta")));
        QVERIFY(recomp::olderVersion(QStringLiteral("1.0.0-beta"), QStringLiteral("1.0.0-beta.1")));
        QVERIFY(recomp::olderVersion(QStringLiteral("0.0.1"), QStringLiteral("0.0.2")));
        QVERIFY(!recomp::olderVersion(QStringLiteral("2.4.0"), QStringLiteral("2.4.0")));
        QVERIFY(!recomp::olderVersion(QStringLiteral("2.4.0"), QStringLiteral("2.4.0-beta.1")));
        QVERIFY(!recomp::olderVersion(QStringLiteral("0.10.4-beta.1"), QStringLiteral("0.9.0-beta.1")));
        QVERIFY(!recomp::olderVersion(QStringLiteral("9.9.9"), QStringLiteral("2.4.0")));
        QVERIFY(!recomp::olderVersion(QString(), QStringLiteral("2.4.0")));
        QVERIFY(!recomp::olderVersion(QStringLiteral("a version"), QStringLiteral("2.4.0")));
    }

    // An OSD/OS update that raised an engine's pin: the engine downloaded
    // before, of an older version, downloaded again at the version pinned
    // as the backend starts, the user's folder and portable.txt kept; one
    // of the version pinned or newer left as it is, as is one with the
    // Arcade module off, and nothing downloaded for one not installed. A
    // download that failed is tried again, saying nothing.
    void raiseWithUpdate() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        writeFile(data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        const QString system = QStringLiteral("linux-x86_64");
        const QString folder = recomp::installFolder(cps2(), data.path());
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        const QByteArray pinned = cps2().version.toLatin1();
        m_served.insert(path, gzip(tar(release(QStringLiteral("CPS2Recomp"), QString(), pinned))));
        const QString marker = folder + QStringLiteral("/as it was");
        // The engine as a download of a version put it, with a file of its
        // folder that a download again takes away.
        const auto installed = [&](const QByteArray &version) {
            for (const Item &item : release(QStringLiteral("CPS2Recomp"), QString(), version)) {
                if (item.path.endsWith(QLatin1Char('/')))
                    continue;
                const QString file = folder + item.path.mid(QStringLiteral("CPS2Recomp").size());
                writeFile(file, item.data);
                QFile::setPermissions(file, QFile::Permissions(0x7755));
            }
            writeFile(marker, "\n");
        };
        // A backend's start: the version installed a second after it.
        const auto started = [&](bool on) {
            AppCore core(data.path(), data.path());
            core.save_setting(QStringLiteral("com.osdos.arcade"), QStringLiteral("enabled"), on);
            ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
            arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
            QTest::qWait(300);
            [&] {
                QCOMPARE(core.is_module_enabled(QStringLiteral("com.osdos.arcade")), on);
                QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
                QCOMPARE(message(arcade), QString());
                QCOMPARE(leftovers(data.path()), QStringList());
            }();
            return arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString();
        };

        // Not installed: nothing downloaded.
        QCOMPARE(started(true), QString());
        QVERIFY(!QFileInfo::exists(folder));

        // Older: the version pinned in its place, the user's kept.
        installed("2.1.0");
        writeFile(folder + QStringLiteral("/user/Test Fighter/settings.ini"), "widescreen=1\n");
        writeFile(folder + QStringLiteral("/portable.txt"), "kept\n");
        QCOMPARE(started(true), QString::fromLatin1(pinned));
        QVERIFY(!QFileInfo::exists(marker));
        QCOMPARE(contents(folder + QStringLiteral("/user/Test Fighter/settings.ini")), QByteArray("widescreen=1\n"));
        QCOMPARE(contents(folder + QStringLiteral("/portable.txt")), QByteArray("kept\n"));

        // The version pinned, and a newer one: as they are.
        installed(pinned);
        QCOMPARE(started(true), QString::fromLatin1(pinned));
        QVERIFY(QFileInfo::exists(marker));
        installed("99.0.0");
        QCOMPARE(started(true), QStringLiteral("99.0.0"));
        QVERIFY(QFileInfo::exists(marker));

        // The Arcade module off: an older one as it is, until it is turned
        // on.
        installed("2.1.0");
        QCOMPARE(started(false), QStringLiteral("2.1.0"));
        QVERIFY(QFileInfo::exists(marker));
        const QString module = QStringLiteral("com.osdos.arcade");
        AppCore core(data.path(), data.path());
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        core.registerModule(module, QStringLiteral("arcadeBackend"), &arcade, nullptr);
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        QTest::qWait(300);
        QVERIFY(!downloading(arcade));
        QVERIFY(core.save_setting(module, QStringLiteral("enabled"), true));
        QTRY_COMPARE_WITH_TIMEOUT(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(),
                                  QString::fromLatin1(pinned), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QVERIFY(!QFileInfo::exists(marker));
        QCOMPARE(message(arcade), QString());

        // The download failing as the backend starts (a cold boot's, the
        // network not up yet): the engine's row says nothing of it, and
        // the Arcade screen opened (refresh()) tries again.
        installed("2.1.0");
        {
            AppCore core(data.path(), data.path());
            core.save_setting(module, QStringLiteral("enabled"), true);
            ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
            arcade.setRecompArchive(kCps2, QUrl(base() + QStringLiteral("/release/not-there.tar.gz")),
                                    sha256(m_served.value(path)));
            QTest::qWait(300);
            QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
            QCOMPARE(message(arcade), QString());
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
            QVERIFY(QFileInfo::exists(marker));
            arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
            arcade.refresh();
            QTRY_COMPARE_WITH_TIMEOUT(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(),
                                      QString::fromLatin1(pinned), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
            QVERIFY(!QFileInfo::exists(marker));
            QCOMPARE(message(arcade), QString());
        }
    }

    // On a disk that is short (a Raspberry Pi's system partition): what is
    // there whole is packed before an update is downloaded, the update's
    // programs come out packed, and a game's is unpacked as it is played.
    // With too little for that too, nothing is downloaded, the version
    // there stays, and the engine's row says why.
    void shortDisk() {
        Setup setup(true);
        const QString system = QStringLiteral("linux-x86_64");
        const QString module = QStringLiteral("com.osdos.arcade");
        writeFile(setup.data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        const QString program = recomp::programPath(cps2(), setup.folder, system, QStringLiteral("fighter"));
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        const auto engine = [&](const QByteArray &version) {
            QList<Item> items = release(QStringLiteral("CPS2Recomp"), QString(), version);
            items << Item{ QStringLiteral("CPS2Recomp/fighter"), bigProgram(), 0755 };
            return items;
        };
        const auto installed = [&](const QByteArray &version) {
            QDir(setup.folder).removeRecursively();
            for (const Item &item : engine(version)) {
                if (item.path.endsWith(QLatin1Char('/')))
                    continue;
                const QString file = setup.folder + item.path.mid(QStringLiteral("CPS2Recomp").size());
                writeFile(file, item.data);
                QFile::setPermissions(file, QFile::Permissions(0x7755));
            }
        };
        m_served.insert(path, gzip(tar(engine(cps2().version.toLatin1()))));
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });

        // Too little: said, and not tried again.
        installed("2.1.0");
        {
            const Disk disk(1000);
            AppCore core(setup.data.path(), setup.data.path());
            core.save_setting(module, QStringLiteral("enabled"), true);
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
            arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
            QTRY_VERIFY_WITH_TIMEOUT(!message(arcade).isEmpty(), 10000);
            QVERIFY2(message(arcade).startsWith(QStringLiteral("Not updated to %1: No room on the disk").arg(cps2().version)),
                     qPrintable(message(arcade)));
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
            QCOMPARE(leftovers(setup.data.path()), QStringList());
            // Whole before, packed for the room it would give.
            QVERIFY(!QFileInfo::exists(program) && QFileInfo::exists(recomp::packedPath(program)));
            const qsizetype asked = m_requests.size();
            arcade.refresh();
            QTest::qWait(300);
            QCOMPARE(m_requests.size(), asked);
        }

        // Short: packed, updated, played.
        installed("2.1.0");
        const Disk disk(qint64(2) * 1000 * 1000 * 1000);
        AppCore core(setup.data.path(), setup.data.path());
        core.save_setting(module, QStringLiteral("enabled"), true);
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        QTRY_COMPARE_WITH_TIMEOUT(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), cps2().version, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QVERIFY(!QFileInfo::exists(program) && QFileInfo::exists(recomp::packedPath(program)));
        QVERIFY(QFileInfo(recomp::launcherPath(cps2(), setup.folder, system)).isExecutable());
        readAll(arcade);
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY2(arcade.play(QStringLiteral("tfightu")), qPrintable(arcade.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(linesOf(log).last(), QStringLiteral("end"));
        QVERIFY(QFileInfo::exists(program));
    }

    // A game plays in the version there while a newer one downloads, which
    // goes into place once the game has ended.
    void playsWhileRaised() {
        Setup setup(true);
        const QString system = QStringLiteral("linux-x86_64");
        writeFile(setup.data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        const auto engine = [&](const QByteArray &version) {
            QList<Item> items = release(QStringLiteral("CPS2Recomp"), QString(), version);
            items << Item{ QStringLiteral("CPS2Recomp/fighter"), kFakeProgram, 0755 };
            return items;
        };
        QDir(setup.folder).removeRecursively();
        for (const Item &item : engine("2.1.0")) {
            if (item.path.endsWith(QLatin1Char('/')))
                continue;
            const QString file = setup.folder + item.path.mid(QStringLiteral("CPS2Recomp").size());
            writeFile(file, item.data);
            QFile::setPermissions(file, QFile::Permissions(0x7755));
        }
        const QString marker = setup.folder + QStringLiteral("/as it was");
        writeFile(marker, "\n");
        m_served.insert(path, gzip(tar(engine(cps2().version.toLatin1()))));
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "wait");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        AppCore core(setup.data.path(), setup.data.path());
        core.save_setting(QStringLiteral("com.osdos.arcade"), QStringLiteral("enabled"), true);
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        // (no answer until the sets are read)
        arcade.setRaiseRetry(600000);
        arcade.setRecompArchive(kCps2, QUrl(QStringLiteral("http://127.0.0.1:9/a.tar.gz")), sha256(m_served.value(path)));
        readAll(arcade);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));

        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        arcade.refresh();
        QVERIFY(downloading(arcade));
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY2(arcade.play(QStringLiteral("tfightu")), qPrintable(arcade.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(linesOf(log).size() > 2, 10000);
        // Come down and unpacked beside it, and there it waits.
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(setup.folder + QStringLiteral(".part/CPS2Recomp/fighter")), 10000);
        QTest::qWait(500);
        QVERIFY(downloading(arcade));
        QVERIFY(QFileInfo::exists(marker));
        arcade.leaveGame();
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), cps2().version);
        QVERIFY(!QFileInfo::exists(marker));
        QCOMPARE(leftovers(setup.data.path()), QStringList());

        // The app closing while one waits for a game: the version there
        // stays, and nothing holds the app up.
        ProgramInstaller::Source source = ProgramInstaller::recomp(cps2(), setup.data.path(), system);
        source.archive = QUrl(base() + QString::fromLatin1(path));
        source.sha256 = sha256(m_served.value(path));
        writeFile(marker, "\n");
        {
            ProgramInstaller closing;
            QVERIFY(closing.hold());
            closing.start(source);
            QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(setup.folder + QStringLiteral(".part/CPS2Recomp/fighter")), 10000);
            QTest::qWait(300);
            QVERIFY(closing.running());
        }
        QTRY_COMPARE_WITH_TIMEOUT(leftovers(setup.data.path()), QStringList(), 10000);
        QVERIFY(QFileInfo::exists(marker));
    }

    // While a video has the screen nothing is raised, nor for a moment after
    // it; then the engine's download starts, and a video that starts under
    // it finds it waiting where it is.
    void raiseWaitsForTheScreen() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        writeFile(data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        const QString system = QStringLiteral("linux-x86_64");
        const QString folder = recomp::installFolder(cps2(), data.path());
        for (const Item &item : release(QStringLiteral("CPS2Recomp"), QString(), "2.1.0")) {
            if (!item.path.endsWith(QLatin1Char('/')))
                writeFile(folder + item.path.mid(QStringLiteral("CPS2Recomp").size()), item.data);
        }
        RangeServer server;
        server.body = gzip(tar(release(QStringLiteral("CPS2Recomp"), QString(), cps2().version.toLatin1())));
        server.breaksOff = server.body.size() / 2;
        server.stalls = true;
        AppCore core(data.path(), data.path());
        core.save_setting(QStringLiteral("com.osdos.arcade"), QStringLiteral("enabled"), true);
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.setRecompArchive(kCps2, server.url(QStringLiteral("/a.tar.gz")), sha256(server.body));
        arcade.setScreenFreeDelay(300);
        arcade.setScreenTaken(true);
        QTest::qWait(200);
        arcade.refresh();
        QVERIFY(!downloading(arcade));
        QCOMPARE(server.asked.size(), 0);
        // Two videos of a list, one after another.
        arcade.setScreenTaken(false);
        QTest::qWait(100);
        arcade.setScreenTaken(true);
        QTest::qWait(400);
        QVERIFY(!downloading(arcade));
        arcade.setScreenTaken(false);
        QTRY_COMPARE(server.asked.size(), 1);
        const QString part = folder + QStringLiteral(".tar.gz.part");
        QTRY_COMPARE(QFileInfo(part).size(), server.breaksOff);
        QVERIFY(!arcade.recompInfo(kCps2).value(QStringLiteral("paused")).toBool());
        arcade.setScreenTaken(true);
        QVERIFY(downloading(arcade));
        QVERIFY(arcade.recompInfo(kCps2).value(QStringLiteral("paused")).toBool());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
        server.breaksOff = -1;
        server.stalls = false;
        arcade.setScreenTaken(false);
        QTRY_COMPARE_WITH_TIMEOUT(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), cps2().version, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
        QCOMPARE(server.asked.size(), 2);
        QVERIFY(server.asked.last().startsWith("bytes="));
        QCOMPARE(leftovers(data.path()), QStringList());
    }

    // A raise whose server never answers (a cold boot's network not up yet)
    // is tried again by itself, however often.
    void raiseWaitsForNetwork() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        writeFile(data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        const QString system = QStringLiteral("linux-x86_64");
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        m_served.insert(path, gzip(tar(release(QStringLiteral("CPS2Recomp"), QString(), cps2().version.toLatin1()))));
        const QString folder = recomp::installFolder(cps2(), data.path());
        for (const Item &item : release(QStringLiteral("CPS2Recomp"), QString(), "2.1.0")) {
            if (!item.path.endsWith(QLatin1Char('/')))
                writeFile(folder + item.path.mid(QStringLiteral("CPS2Recomp").size()), item.data);
        }
        // (a port nothing listens on)
        QTcpServer closed;
        QVERIFY(closed.listen(QHostAddress::LocalHost));
        const QString nowhere = QStringLiteral("http://127.0.0.1:%1/a.tar.gz").arg(closed.serverPort());
        closed.close();
        AppCore core(data.path(), data.path());
        core.save_setting(QStringLiteral("com.osdos.arcade"), QStringLiteral("enabled"), true);
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        arcade.setRaiseRetry(20);
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.setRecompArchive(kCps2, QUrl(nowhere), sha256(m_served.value(path)));
        QTest::qWait(1500);   // (some six tries, twice as many as a raise cut short has)
        QCOMPARE(message(arcade), QString());
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
        arcade.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        QTRY_COMPARE_WITH_TIMEOUT(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), cps2().version, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QCOMPARE(message(arcade), QString());
    }

    // An engine's download the network cut short: what came of its archive
    // stays, counts as room it needs no more, and the next download goes on
    // from there. As the app starts, what came of the archive this version of
    // the app pins stays too, not another's; removing an engine takes it away.
    void downloadGoesOn() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        const QString system = QStringLiteral("linux-x86_64");
        const QString folder = recomp::installFolder(cps2(), data.path());
        const QString part = folder + QStringLiteral(".tar.gz.part");
        RangeServer server;
        server.body = gzip(tar(release(QStringLiteral("CPS2Recomp"), QString(), cps2().version.toLatin1())));
        const qint64 half = server.body.size() / 2;
        const QUrl url = server.url(QStringLiteral("/a.tar.gz"));
        {
            AppCore core(data.path(), data.path());
            ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
            arcade.setRecompArchive(kCps2, url, sha256(server.body));
            const auto cutShort = [&] {
                server.breaksOff = half;
                arcade.downloadRecomp(kCps2);
                const bool ended = QTest::qWaitFor([&] { return !downloading(arcade); }, 10000);
                server.breaksOff = -1;
                server.asked.clear();
                return ended && !message(arcade).isEmpty() && QFileInfo(part).size() == half && partial::kept(part, url);
            };
            QVERIFY(cutShort());
            // Too little room for the rest and what comes out of it.
            const qint64 needed = qint64(double(server.body.size()) * (targz::consumes() ? 1.25 : 2.25));
            {
                const auto freeSpace = ProgramInstaller::freeSpace;
                const auto restore = qScopeGuard([&] { ProgramInstaller::freeSpace = freeSpace; });
                ProgramInstaller::freeSpace = [&](const QString &) { return needed - half - 1; };
                arcade.downloadRecomp(kCps2);
                QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
                QVERIFY2(message(arcade).startsWith(QStringLiteral("No room on the disk")), qPrintable(message(arcade)));
                QCOMPARE(leftovers(data.path()), QStringList());
                // Run from the ISO, in memory: what makes the room there, and
                // the question before the download says that it won't last.
                QTemporaryDir run;
                writeFile(run.filePath(QStringLiteral("osdos-iso/osdos/system.squashfs")));
                qputenv("OSDOS_RUN_DIR", run.path().toUtf8());
                const auto ashore = qScopeGuard([] { qunsetenv("OSDOS_RUN_DIR"); });
                arcade.downloadRecomp(kCps2);
                QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
                QVERIFY2(message(arcade).startsWith(QStringLiteral("Install OSD/OS to a disk first")), qPrintable(message(arcade)));
                const QVariantMap ask = arcade.recompInfo(kCps2).value(QStringLiteral("ask")).toMap();
                QVERIFY2(ask.value(QStringLiteral("about")).toString().endsWith(QStringLiteral("Install to Disk keeps it")),
                         qPrintable(ask.value(QStringLiteral("about")).toString()));
            }
            QVERIFY(cutShort());
            arcade.downloadRecomp(kCps2);
            QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
            QCOMPARE(message(arcade), QString());
            QCOMPARE(server.asked, QList<QByteArray>{ "bytes=" + QByteArray::number(half) + '-' });
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("version")).toString(), cps2().version);
            QCOMPARE(leftovers(data.path()), QStringList());
            QVERIFY(!QFileInfo::exists(partial::noteOf(part)));
            QVERIFY(cutShort());
            arcade.removeRecomp(kCps2);
            QVERIFY(!QFileInfo::exists(part) && !QFileInfo::exists(partial::noteOf(part)));
            QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade), 10000);
        }
        const QUrl pinned = ProgramInstaller::recomp(cps2(), data.path(), recomp::systemOf(recomp::thisOs(), QSysInfo::currentCpuArchitecture())).archive;
        for (const QUrl &of : { pinned, url }) {
            writeFile(part, "what came of it");
            writeFile(partial::noteOf(part), of.toEncoded() + "\n\"first\"\n4000\n");
            AppCore core(data.path(), data.path());
            ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
            QCOMPARE(QFileInfo::exists(part), of == pinned && !pinned.isEmpty());
            QCOMPARE(QFileInfo::exists(partial::noteOf(part)), of == pinned && !pinned.isEmpty());
        }
    }

    // An engine turned on and off, as its row and its page in Settings →
    // Arcade do ("recomp_on.<its id>"): on, it is downloaded and in use once
    // it is there; off, nothing of it is offered while its programs stay,
    // and on again it needs no download; off while it downloads, that stops
    // and nothing of it is left; off while it waits for another's, it waits
    // no more; removed, it is off, and isn't downloaded again by itself. Its
    // row says each of them, what is asked before a download first.
    void turnedOnAndOff() {
        Setup setup(false);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeFile(setup.data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        const QString module = QStringLiteral("com.osdos.arcade");
        const QString key = QStringLiteral("recomp_on.") + kCps2;
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), QStringLiteral("linux-x86_64")).toLatin1();
        QList<Item> items = release(QStringLiteral("CPS2Recomp"), QString(), cps2().version.toLatin1());
        items << Item{ QStringLiteral("CPS2Recomp/fighter"), "a stand-in game\n", 0755 };
        m_served.insert(path, gzip(tar(items)));
        const QUrl url(base() + QString::fromLatin1(path));
        const QString hash = sha256(m_served.value(path));

        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        core.registerModule(module, QStringLiteral("arcadeBackend"), &arcade, nullptr);
        arcade.setRecompArchive(kCps2, url, hash);
        readAll(arcade);
        QHash<QString, QVariantMap> rows;
        connect(&arcade, &ArcadeBackend::dynamicOptionsReady, this, [&rows](const QString &of, const QVariant &choices) {
            rows.insert(of, choices.toList().value(0).toMap());
        });
        const auto label = [&] { return rows.value(key).value(QStringLiteral("label")).toString(); };
        const auto listed = [&] { return ids(arcade.filters()).contains(kCps2); };
        const auto asked = [&] {
            return std::count_if(m_requests.cbegin(), m_requests.cend(),
                                 [&path](const QByteArray &request) { return request.startsWith("GET " + path); });
        };

        // Not here: off, and asked first, by its size.
        QVERIFY(!arcade.recompWanted(kCps2));
        arcade.recompRows();
        QCOMPARE(rows.size(), arcade.recompProjects().size());
        QCOMPARE(label(), QStringLiteral("Off"));
        QCOMPARE(rows.value(key).value(QStringLiteral("on")).toBool(), false);
        const QVariantMap ask = rows.value(key).value(QStringLiteral("ask")).toMap();
        QCOMPARE(ask.value(QStringLiteral("question")).toString(), QStringLiteral("Download CPS-2 Recomp?"));
        QCOMPARE(ask.value(QStringLiteral("about")).toString(),
                 QStringLiteral("S%1 to download, and up to three times that on the disk").arg(cps2().size.mid(1)));
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("ask")).toMap(), ask);

        // Turned on by its row: downloaded, then in use.
        const auto before = asked();
        QVERIFY(core.save_setting(module, key, true));
        QVERIFY(downloading(arcade));
        QVERIFY(label().endsWith(QLatin1Char('%')));
        QCOMPARE(rows.value(key).value(QStringLiteral("id")).toString(), QStringLiteral("on"));
        QTRY_COMPARE_WITH_TIMEOUT(label(), QStringLiteral("On"), 10000);
        QVERIFY(!rows.value(key).contains(QStringLiteral("ask")));
        QTRY_VERIFY_WITH_TIMEOUT(arcade.recompPlays(kCps2, QStringLiteral("tfightu")), 10000);
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        QVERIFY(listed());
        QCOMPARE(asked(), before + 1);

        // Off: its programs stay, and nothing of it is offered; and on
        // again, all of it at once, with no download.
        QVERIFY(core.save_setting(module, key, false));
        QCOMPARE(label(), QStringLiteral("Off"));
        QVERIFY(!rows.value(key).contains(QStringLiteral("ask")));
        QVERIFY(arcade.recompInstalled(kCps2) && !arcade.recompOn(kCps2));
        QVERIFY(QFileInfo::exists(setup.folder + QStringLiteral("/cps2recomp-launcher")));
        QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
        QCOMPARE(ids(arcade.engineChoices(QStringLiteral("tfightu"))), QStringList({ "auto", "mame" }));
        QVERIFY(!listed());
        QVERIFY(!ids(arcade.requestEntries(QStringLiteral("top")).toList(), "path").contains(kCps2));
        arcade.setRecompOn(kCps2, true);
        QCOMPARE(core.get_setting(module, key).toBool(), true);
        QCOMPARE(label(), QStringLiteral("On"));
        QVERIFY(arcade.filterPending(kCps2));
        QTRY_VERIFY_WITH_TIMEOUT(arcade.recompPlays(kCps2, QStringLiteral("tfightu")), 10000);
        QVERIFY(listed() && !arcade.filterPending(kCps2));
        QCOMPARE(asked(), before + 1);

        // Its list's row on the main menu: off until it is turned on, there
        // while the engine is on, its list shown for it whatever Menu
        // Filters says.
        QCOMPARE(arcade.get_menu_entries(), QVariantList());
        arcade.setRecompOnMenu(kCps2, true);
        QCOMPARE(core.get_setting(module, QStringLiteral("recomp_menu.") + kCps2).toBool(), true);
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("onMenu")).toBool(), true);
        const QVariantList menu = arcade.get_menu_entries();
        QCOMPARE(menu.size(), 1);
        QCOMPARE(menu.first().toMap().value(QStringLiteral("name")).toString(), QStringLiteral("CPS-2 Recomp"));
        QCOMPARE(menu.first().toMap().value(QStringLiteral("params")).toMap(),
                 QVariantMap({ { QStringLiteral("engineList"), kCps2 } }));
        const auto onMainMenu = [&core] {
            QSignalSpy loaded(&core, &AppCore::modulesLoaded);
            core.scan_for_modules();
            const QVariantList modules = loaded.value(0).value(0).toList();
            return ids(modules, "name").contains(QStringLiteral("CPS-2 Recomp"));
        };
        QVERIFY(onMainMenu());
        QVERIFY(core.save_setting(module, QStringLiteral("menu_filters"), QVariantMap{ { kCps2, false } }));
        QVERIFY(!listed());
        arcade.setMenuList(kCps2);
        QVERIFY(listed());
        arcade.setMenuList(QString());
        QVERIFY(!listed());
        QVERIFY(core.save_setting(module, QStringLiteral("menu_filters"), QVariantMap{ { kCps2, true } }));
        arcade.setRecompOn(kCps2, false);
        QCOMPARE(arcade.get_menu_entries(), QVariantList());
        QVERIFY(!onMainMenu());
        arcade.setRecompOn(kCps2, true);
        QVERIFY(onMainMenu());

        // Removed: off, whose setting stays, and not downloaded again as the
        // Arcade is opened.
        arcade.removeRecomp(kCps2);
        QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(label(), QStringLiteral("Off"), 10000);
        QCOMPARE(core.get_setting(module, key).toBool(), false);
        arcade.refresh();
        QTest::qWait(200);
        QVERIFY(!downloading(arcade) && !arcade.recompInstalled(kCps2));

        // Off while it downloads (a server that keeps it waiting): stopped,
        // with nothing said of it, nothing left, and off.
        QTcpServer slow;
        QVERIFY(slow.listen(QHostAddress::LocalHost));
        connect(&slow, &QTcpServer::newConnection, &slow, [&slow] {
            QTcpSocket *socket = slow.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                if (!socket->readAll().startsWith("GET"))
                    return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n" + QByteArray(100, 'x'));
                // (in two, as progress is said no oftener than that)
                QTimer::singleShot(300, socket, [socket] { socket->write(QByteArray(400, 'x')); });
            });
        });
        arcade.setRecompArchive(kCps2, QUrl(QStringLiteral("http://127.0.0.1:%1/a.tar.gz").arg(slow.serverPort())), hash);
        arcade.setRecompOn(kCps2, true);
        QTRY_COMPARE_WITH_TIMEOUT(label(), QStringLiteral("45%"), 10000);
        arcade.setRecompOn(kCps2, false);
        QVERIFY(!downloading(arcade));
        QCOMPARE(label(), QStringLiteral("Off"));
        QCOMPARE(message(arcade), QString());
        QCOMPARE(leftovers(setup.data.path()), QStringList());
        // On, off and on again at once: it goes on, from its start.
        arcade.setRecompOn(kCps2, true);
        arcade.setRecompOn(kCps2, false);
        arcade.setRecompArchive(kCps2, url, hash);
        arcade.setRecompOn(kCps2, true);
        QTRY_COMPARE_WITH_TIMEOUT(label(), QStringLiteral("On"), 10000);
        QCOMPARE(leftovers(setup.data.path()), QStringList());

        // One waiting for another's download to end, turned off meanwhile.
        const QString cave = QStringLiteral("spelunkomp");
        writeSiblingCatalogs(setup.data.path());
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        arcade.setRecompArchive(cave, QUrl(base() + QStringLiteral("/release/not-there.tar.gz")), hash);
        arcade.downloadRecomp(kCps2);
        QVERIFY(downloading(arcade));
        arcade.setRecompOn(cave, true);
        const QString caveKey = QStringLiteral("recomp_on.") + cave;
        QCOMPARE(rows.value(caveKey).value(QStringLiteral("label")).toString(), QStringLiteral("Waiting"));
        QCOMPARE(rows.value(caveKey).value(QStringLiteral("note")).toString(),
                 QStringLiteral("Its download starts once CPS-2 Recomp's has ended"));
        arcade.setRecompOn(cave, false);
        QCOMPARE(rows.value(caveKey).value(QStringLiteral("label")).toString(), QStringLiteral("Off"));
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade), 10000);
        QTest::qWait(100);
        QVERIFY(!downloading(arcade, cave) && !arcade.recompInfo(cave).value(QStringLiteral("waiting")).toBool());
        // Asked for, and its download failing: on, and why on its row.
        arcade.setRecompOn(cave, true);
        QTRY_COMPARE_WITH_TIMEOUT(rows.value(caveKey).value(QStringLiteral("label")).toString(), QStringLiteral("Failed"), 10000);
        QCOMPARE(rows.value(caveKey).value(QStringLiteral("note")).toString(),
                 QStringLiteral("Not downloaded: ") + message(arcade, cave));
        QVERIFY(rows.value(caveKey).value(QStringLiteral("on")).toBool());
    }

    // An OSD/OS update that brings an engine: turned on, and so downloaded,
    // where the user plays in one downloaded before; not where none is here
    // or every one is off, nor one turned off itself, nor the first time all
    // are known. And one that is on and isn't here (OSD/OS Setup's choice, a
    // download that failed) downloaded as the app starts.
    void newInUpdate() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        writeSiblingCatalogs(data.path());
        writeFile(data.path() + QStringLiteral("/modules/arcade/manifest.json"),
                  R"({"id": "com.osdos.arcade", "name": "Arcade", "entry_point_qml": "views/Root.qml",
                      "settings": [{"key": "enabled", "type": "toggle", "default": "ON"}]})");
        const QString module = QStringLiteral("com.osdos.arcade");
        const QString cave = QStringLiteral("spelunkomp");
        const recomp::Project spelunkomp = projectOf(cave);
        const QByteArray path = "/release/" + recomp::archiveName(spelunkomp, QStringLiteral("linux-x86_64")).toLatin1();
        m_served.insert(path, gzip(tar({ { QStringLiteral("Spelunkomp/"), {}, 0755, '5' },
                                         { QStringLiteral("Spelunkomp/spelunkomp-launcher"), "a stand-in launcher\n", 0755 },
                                         { QStringLiteral("Spelunkomp/SOURCE.txt"),
                                           "Source: https://example.invalid/spelunkomp/tree/" + spelunkomp.version.toLatin1()
                                               + "\n" } })));
        const QString caveFolder = recomp::installFolder(spelunkomp, data.path());
        // A start of the app after an update, with the engines known before
        // it and what is on; whether Spelunkomp is here after it, and was
        // turned on.
        const auto started = [&](const QVariant &known, const QVariantMap &on) {
            QDir(caveFolder).removeRecursively();
            QFile::remove(data.path() + QStringLiteral("/config.json"));
            AppCore core(data.path(), data.path());
            core.save_setting(module, QStringLiteral("enabled"), true);
            if (known.isValid())
                core.save_setting(module, QStringLiteral("recomp_known"), known);
            core.save_setting(module, QStringLiteral("recomp_on"), on);
            ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
            core.registerModule(module, QStringLiteral("arcadeBackend"), &arcade, nullptr);
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
            for (const recomp::Project &project : arcade.recompProjects())
                arcade.setRecompArchive(project.id, QUrl(base() + QStringLiteral("/release/not-there")), QString(64, QLatin1Char('0')));
            arcade.setRecompArchive(cave, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
            QTest::qWait(300);
            [&] {
                QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade, cave) && !downloading(arcade), 10000);
                // Known now, whatever came of them.
                QVERIFY(core.get_setting(module, QStringLiteral("recomp_known")).toStringList().contains(cave));
            }();
            return QString(arcade.recompInstalled(cave) ? QStringLiteral("here") : QStringLiteral("not here"))
                   + (core.get_setting(module, QStringLiteral("recomp_on.") + cave).toBool() ? QStringLiteral(", on") : QString());
        };
        const QStringList others{ kCps2, QStringLiteral("sf3comp"), QStringLiteral("neogecomp"), QStringLiteral("tadprograms") };

        // None here: nothing.
        QCOMPARE(started(others, {}), QStringLiteral("not here"));
        // CPS-2 Recomp here, on as one never turned is: the new one too.
        for (const Item &item : release(QStringLiteral("CPS2Recomp"), QString(), cps2().version.toLatin1())) {
            if (!item.path.endsWith(QLatin1Char('/')))
                writeFile(recomp::installFolder(cps2(), data.path()) + item.path.mid(QStringLiteral("CPS2Recomp").size()), item.data);
        }
        QCOMPARE(started(others, {}), QStringLiteral("here, on"));
        // The engines known for the first time, and one known before: none
        // is new.
        QCOMPARE(started(QVariant(), {}), QStringLiteral("not here"));
        QCOMPARE(started(QStringList(others) << cave, {}), QStringLiteral("not here"));
        // The one here off; the new one turned off itself.
        QCOMPARE(started(others, { { kCps2, false } }), QStringLiteral("not here"));
        QCOMPARE(started(others, { { cave, false } }), QStringLiteral("not here"));
        // On and not here, new or not.
        QCOMPARE(started(QStringList(others) << cave, { { cave, true } }), QStringLiteral("here, on"));
    }

    // One engine's download at a time: another asked for meanwhile waits,
    // says for which, can't be asked for again nor removed, and starts as
    // the first ends, whether that one passed or failed.
    void downloadsOneAtATime() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        writeCatalog(data.path());
        writeSiblingCatalogs(data.path());
        AppCore core(data.path(), data.path());
        ArcadeBackend arcade(data.path(), data.path(), &core, nullptr);
        arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        const QString system = QStringLiteral("linux-x86_64");
        const QString cave = QStringLiteral("spelunkomp");
        const recomp::Project spelunkomp = projectOf(cave);
        const QByteArray cps2Path = "/release/" + recomp::archiveName(cps2(), system).toLatin1();
        const QByteArray cavePath = "/release/" + recomp::archiveName(spelunkomp, system).toLatin1();
        m_served.insert(cps2Path, gzip(tar(release(QStringLiteral("CPS2Recomp"), QString()))));
        m_served.insert(cavePath, gzip(tar({ { QStringLiteral("Spelunkomp/"), {}, 0755, '5' },
                                             { QStringLiteral("Spelunkomp/spelunkomp-launcher"), "a stand-in launcher\n", 0755 },
                                             { QStringLiteral("Spelunkomp/SOURCE.txt"),
                                               "Source: https://example.invalid/spelunkomp/tree/v0.8.0-beta.1\n" } })));
        const auto served = [&](const QString &id, const QByteArray &path, bool right) {
            arcade.setRecompArchive(id, QUrl(base() + QString::fromLatin1(path)),
                                    right ? sha256(m_served.value(path)) : QString(64, QLatin1Char('0')));
        };
        const auto waiting = [&](const QString &id) {
            return arcade.recompInfo(id).value(QStringLiteral("waiting")).toBool();
        };

        served(kCps2, cps2Path, true);
        served(cave, cavePath, true);
        arcade.downloadRecomp(kCps2);
        arcade.downloadRecomp(cave);
        QVERIFY(downloading(arcade, kCps2));
        QVERIFY(!downloading(arcade, cave));
        QVERIFY(waiting(cave));
        QCOMPARE(arcade.recompInfo(cave).value(QStringLiteral("waitingFor")).toString(), cps2().name);
        arcade.downloadRecomp(cave);
        arcade.removeRecomp(cave);
        QVERIFY(waiting(cave) && !removing(arcade, cave));
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade, kCps2) && !downloading(arcade, cave) && !waiting(cave), 10000);
        QCOMPARE(message(arcade, kCps2), QString());
        QCOMPARE(message(arcade, cave), QString());
        QVERIFY(arcade.recompInstalled(kCps2));
        QVERIFY(arcade.recompInstalled(cave));
        QCOMPARE(leftovers(data.path()), QStringList());

        // The first failing: the next starts all the same.
        served(kCps2, cps2Path, false);
        arcade.downloadRecomp(kCps2);
        arcade.downloadRecomp(cave);
        QVERIFY(waiting(cave));
        QTRY_VERIFY_WITH_TIMEOUT(!downloading(arcade, kCps2) && !downloading(arcade, cave) && !waiting(cave), 10000);
        QVERIFY2(message(arcade, kCps2).contains(QStringLiteral("not the file expected")), qPrintable(message(arcade, kCps2)));
        QCOMPARE(message(arcade, cave), QString());
        QCOMPARE(leftovers(data.path()), QStringList());
    }
#endif

    // A set checked as its program looks for its files (recomp::checkSet()):
    // in its zip by their CRC-32 whatever their names, the parent's zip
    // beside it for what a clone takes from it, another region's program
    // and key (and graphics where it has its own), a CPS-2 key needed and
    // a CPS-1 needing none; in a folder by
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
        QCOMPARE(verdict.problem, QStringLiteral("tb.7a is not the file its program is made from (CRC32 %1, expected %2)")
                                      .arg(recomp::crc32Of("another dump of it\n"), 8, 16, QLatin1Char('0'))
                                      .arg(recomp::crc32Of(romData("tb.7a")), 8, 16, QLatin1Char('0')));
        QFile::remove(games + QStringLiteral("/tbrawl/tb.7a"));
        verdict = check(QStringLiteral("tbrawl"), QStringLiteral("tbrawl"));
        QCOMPARE(verdict.problem, QStringLiteral("Missing file: tb.7a"));
        // Another region's set with graphics of its own: those, not the
        // game's; and without them it names its own.
        QCOMPARE(catalog.gameOf(QStringLiteral("tbrawlj")), brawler);
        writeSetFolder(games + QStringLiteral("/tbrawlj"), { "tbj.11f", "tbj.7a", "tb.12b", "tb.11c" });
        verdict = check(QStringLiteral("tbrawlj"), QStringLiteral("tbrawlj"));
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QFile::remove(games + QStringLiteral("/tbrawlj/tbj.7a"));
        writeSetFolder(games + QStringLiteral("/tbrawlj"), { "tb.7a" });
        verdict = check(QStringLiteral("tbrawlj"), QStringLiteral("tbrawlj"));
        QCOMPARE(verdict.problem, QStringLiteral("Missing file: tbj.7a"));
        // Not a zip at all.
        writeFile(games + QStringLiteral("/tfightu.zip"), "not a zip");
        verdict = check(QStringLiteral("tfightu"), QStringLiteral("tfightu.zip"));
        QVERIFY(!verdict.ok);
        QCOMPARE(verdict.problem, QStringLiteral("tfightu.zip is not a zip or 7z file it can read"));
    }

    // Neogecomp's hacks and retranslations: a set of its own that names the
    // game it is made of and the BIOS set, both beside it. One without either
    // says where the file may be; a patched file with the original's CRC-32
    // is told from the original's by its SHA-1, in a zip, a 7z and a folder;
    // LAN Play hands on all three archives. In the lists, where neither MAME
    // nor FinalBurn Neo knows it, it is under Not Recognized with what the
    // check says until it is whole, then a game by the engine's name for it,
    // played on a 15 kHz screen as the game it is made of is.
    void hackSets() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        // The patched file: other contents than the original's, and four
        // bytes that give them its CRC-32.
        const auto withCrcOf = [](QByteArray data, const QByteArray &original) {
            quint32 table[256];
            for (quint32 i = 0; i < 256; ++i) {
                table[i] = i;
                for (int bit = 0; bit < 8; ++bit)
                    table[i] = (table[i] >> 1) ^ (0xEDB88320u & (0u - (table[i] & 1u)));
            }
            // The register wanted run back over four bytes of 0, against the
            // one the contents leave.
            quint32 back = ~recomp::crc32Of(original);
            for (int byte = 0; byte < 4; ++byte) {
                for (quint32 i = 0; i < 256; ++i) {
                    if ((table[i] >> 24) == (back >> 24)) {
                        back = ((back ^ table[i]) << 8) | i;
                        break;
                    }
                }
            }
            const quint32 suffix = back ^ ~recomp::crc32Of(data);
            for (int byte = 0; byte < 4; ++byte)
                data += char((suffix >> (8 * byte)) & 0xFF);
            return data;
        };
        const QByteArray patched = withCrcOf("the retranslated program", romData("ts3.u2"));
        QCOMPARE(recomp::crc32Of(patched), recomp::crc32Of(romData("ts3.u2")));
        QVERIFY(patched != romData("ts3.u2"));

        Setup setup(true);
        writeSiblingCatalogs(setup.data.path());
        QJsonArray program = romList({ "ts3.u2", "tbios.sp1" });
        QJsonArray own = program.at(0).toArray();
        own.append(QString::fromLatin1(QCryptographicHash::hash(patched, QCryptographicHash::Sha1).toHex()));
        program[0] = own;
        const QJsonObject hack{
            { "id", "streetmm" }, { "name", "Test Street III (retranslation)" }, { "set", "tstreetmm" },
            { "parent", "tstreet3 tbios" }, { "setName", "Test Street III (retranslation)" }, { "board", "neogeo" },
            { "players", 2 }, { "buttons", QJsonArray{ "A", "B", "C", "D" } }, { "display", QJsonArray{} },
            { "screen", QJsonObject{ { "width", 320 }, { "height", 224 }, { "refresh", 59.185606 } } },
            { "files", QJsonObject{ { "program", program }, { "graphics", romList({ "ts3-simm3.0" }) },
                                    { "sound_program", QJsonArray{} }, { "samples", QJsonArray{} }, { "key", QJsonArray{} } } },
            { "others", QJsonArray{} } };
        const recomp::Project neo = projectOf(QStringLiteral("neogecomp"));
        const QString catalogPath = setup.data.path() + QStringLiteral("/modules/arcade/") + neo.sets;
        writeFile(catalogPath, QJsonDocument(QJsonObject{ { "version", neo.version }, { "games", QJsonArray{ hack } },
                                                          { "leftOut", QJsonObject{} } }).toJson());
        const recomp::Catalog catalog = recomp::readCatalog(catalogPath);
        const QString set = QStringLiteral("tstreetmm");
        const recomp::Game *game = catalog.gameOf(set);
        QVERIFY(game);
        QCOMPARE(game->parents, QStringList({ QStringLiteral("tstreet3"), QStringLiteral("tbios") }));
        QTemporaryDir scratch;
        const auto zipOf = [&scratch](const QList<std::pair<QString, QByteArray>> &files) {
            QList<Item> items;
            for (const auto &[name, data] : files)
                items << Item{ name, data, 0644 };
            return zip(items, scratch.path());
        };
        const QString zipPath = setup.games + QStringLiteral("/tstreetmm.zip");
        const QString crc = QStringLiteral("%1").arg(recomp::crc32Of(patched), 8, 16, QLatin1Char('0'));
        const QString altered = QStringLiteral("ts3.u2 has the CRC32 expected (%1) but other contents: it is the original "
                                               "game's, or of another version of the patch").arg(crc);
        writeSetZip(setup.games + QStringLiteral("/tstreet3.zip"), streetFiles());

        // The set without the BIOS set, then without its own file: the
        // original's, which has its CRC-32, isn't it.
        writeFile(zipPath, zipOf({ { QStringLiteral("TS3.U2"), patched } }));
        QCOMPARE(recomp::checkSet(*game, set, zipPath).problem,
                 QStringLiteral("The set has no tbios.sp1 (CRC32 %1): it may be in tstreet3.zip or tbios.zip, which should be beside it")
                     .arg(recomp::crc32Of(romData("tbios.sp1")), 8, 16, QLatin1Char('0')));
        writeSetZip(setup.games + QStringLiteral("/tbios.zip"), { "tbios.sp1" });
        writeFile(zipPath, zipOf({ { QStringLiteral("readme.txt"), "a hack" } }));
        QCOMPARE(recomp::checkSet(*game, set, zipPath).problem, altered);

        // As the lists have it meanwhile, and once it is whole.
        const QString folder = recomp::installFolder(neo, setup.data.path());
        const QString system = QStringLiteral("linux-x86_64");
        writeFile(recomp::launcherPath(neo, folder, system), "a stand-in launcher\n");
        const QString native = recomp::programPath(neo, folder, system, game->id);
        writeFile(native, kFakeProgram);
        QFile::setPermissions(native, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        DisplayHandoff handoff;
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, &handoff);
        readAll(arcade);
        QVERIFY(!arcade.recompPlays(neo.id, set));
        QCOMPARE(arcade.gameDetails(set).value(QStringLiteral("detail")).toString(),
                 QStringLiteral("Test Street III (retranslation), for Neogecomp\n") + altered);
        writeFile(zipPath, zipOf({ { QStringLiteral("TS3.U2"), patched } }));
        recomp::Verdict verdict = recomp::checkSet(*game, set, zipPath);
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        for (const char *beside : { "/tstreet3.zip", "/tbios.zip" })
            QVERIFY2(verdict.stamps.value(setup.games + QLatin1String(beside), QStringLiteral("none")) != QLatin1String("none"), beside);
        QStringList archives;
        for (const QString &archive : recomp::archivesOf(*game, set, zipPath))
            archives << QFileInfo(archive).fileName();
        QCOMPARE(archives, QStringList({ "tstreetmm.zip", "tstreet3.zip", "tbios.zip" }));
        // (a file changed under its name, which opening the list doesn't see)
        arcade.markChanged();
        readAll(arcade);
        QTRY_VERIFY_WITH_TIMEOUT(arcade.recompPlays(neo.id, set), 10000);
        QCOMPARE(arcade.engineOf(set), neo.id);
        QCOMPARE(ids(arcade.filterGames(neo.id, 0, 10), "set"), QStringList{ set });
        QCOMPARE(arcade.gameDetails(set).value(QStringLiteral("name")).toString(), QStringLiteral("Test Street III (retranslation)"));

        // Across on a 15 kHz screen, as the game it is made of, which MAME
        // knows: told of the arcade monitor.
        writeFile(setup.data.path() + QStringLiteral("/prefix/lib/osdos/libSDL3.so.0"), "a stand-in library\n");
        libretro::setPackagePrefix(setup.data.path() + QStringLiteral("/prefix"));
        const auto prefix = qScopeGuard([] { libretro::setPackagePrefix(QString()); });
        const QByteArray display = qgetenv("DISPLAY");
        const QByteArray wayland = qgetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
        qunsetenv("WAYLAND_DISPLAY");
        const auto shown = qScopeGuard([display, wayland] {
            if (!display.isEmpty())
                qputenv("DISPLAY", display);
            if (!wayland.isEmpty())
                qputenv("WAYLAND_DISPLAY", wayland);
        });
        arcade.setScreen(true, QSize(1920, 240), 59.94);
        QCOMPARE(arcade.engineOf(set), neo.id);
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY2(arcade.play(set), qPrintable(arcade.gameDetails(set).value(QStringLiteral("detail")).toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        const QString args = linesOf(log).value(0);
        QVERIFY2(args.contains(zipPath) && args.contains(QStringLiteral("crt_output=2")), qPrintable(args));

        // In a 7z, and in a folder with the BIOS set's zip inside: its own
        // file, and the original's in its place.
        const QString seven = setup.data.path() + QStringLiteral("/seven/tstreetmm.7z");
        const auto rest = QList<std::pair<QString, QByteArray>>{ { QStringLiteral("tbios.sp1"), romData("tbios.sp1") },
                                                                 { QStringLiteral("ts3-simm3.0"), romData("ts3-simm3.0") } };
        writeFile(seven, sevenZip(rest + QList<std::pair<QString, QByteArray>>{ { QStringLiteral("ts3.u2"), patched } }));
        verdict = recomp::checkSet(*game, set, seven);
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        writeFile(seven, sevenZip(rest + QList<std::pair<QString, QByteArray>>{ { QStringLiteral("ts3.u2"), romData("ts3.u2") } }));
        QCOMPARE(recomp::checkSet(*game, set, seven).problem, altered);
        const QString loose = setup.data.path() + QStringLiteral("/loose/tstreetmm");
        writeSetFolder(loose, { "ts3-simm3.0", "ts3.u2" });
        writeSetZip(loose + QStringLiteral("/tbios.zip"), { "tbios.sp1" });
        QCOMPARE(recomp::checkSet(*game, set, loose).problem, altered);
        writeFile(loose + QStringLiteral("/ts3.u2"), patched);
        verdict = recomp::checkSet(*game, set, loose);
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
    }

    // A set its programs can't read as it is (recomp::checkSet() with the
    // kinds they read: SF3comp's zips and folders). A 7z, its files whole,
    // plays from a copy of them in a folder; one whose parent's files are in
    // a 7z beside it, or in a 7z inside a folder set, too; where they read
    // no folder either, not at all, saying what they need. The copy
    // (recomp::makeCopy()): the files taken by their CRC-32 whatever their
    // names in the archive, under the names the list gives them, current
    // while its places are as they were (copyIsCurrent()), nothing of it left
    // where a file is missing; and those no set needs, and one cut short,
    // taken away (dropCopies()).
    void copies() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeSiblingCatalogs(dir.path());
        const recomp::Catalog catalog = recomp::readCatalog(dir.path() + QStringLiteral("/modules/arcade/sf3comp-sets.json"));
        const recomp::Game *street = catalog.gameOf(QStringLiteral("tstreet3"));
        QVERIFY(street);
        const QStringList reads{ "zip", "folder" };
        const QString games = dir.path() + QStringLiteral("/games");
        const QString set = games + QStringLiteral("/tstreet3.7z");
        QList<std::pair<QString, QByteArray>> renamed;
        for (const QString &name : streetFiles())
            renamed.append({ QStringLiteral("dump/") + name.toUpper(), romData(name) });
        writeFile(set, sevenZip(renamed));

        // Read as OSD/OS reads it, it is whole.
        recomp::Verdict verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), set);
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QVERIFY(!verdict.copy);
        QCOMPARE(recomp::formatOf(set), QStringLiteral("7z"));
        // As its programs read it: from a copy.
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), set, reads);
        QVERIFY2(verdict.ok, qPrintable(verdict.problem));
        QVERIFY(verdict.copy);
        QVERIFY(verdict.stamps.contains(set));
        // Programs that read zips alone: not at all.
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), set, { QStringLiteral("zip") });
        QVERIFY(!verdict.ok);
        QVERIFY(!verdict.copy);
        QCOMPARE(verdict.problem, QStringLiteral("needs a .zip"));
        // A folder of the files is one they read as it is.
        const QString folderSet = games + QStringLiteral("/folders/tstreet3");
        writeSetFolder(folderSet, streetFiles());
        QCOMPARE(recomp::formatOf(folderSet), QStringLiteral("folder"));
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), folderSet, reads);
        QVERIFY2(verdict.ok && !verdict.copy, qPrintable(verdict.problem));
        // A 7z missing a file is no set, copy or not.
        writeSet7z(games + QStringLiteral("/short/tstreet3.7z"), { "ts3.u2", "ts3-simm1.0" });
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), games + QStringLiteral("/short/tstreet3.7z"), reads);
        QVERIFY(!verdict.ok);
        QVERIFY(!verdict.copy);
        QVERIFY2(verdict.problem.startsWith(QStringLiteral("The set has no ts3-simm3.0")), qPrintable(verdict.problem));

        // The copy: the list's names, the files' bytes, and what it is made
        // from beside it.
        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        QCOMPARE(recomp::copiesFolder(sf3, dir.path()), dir.path() + QStringLiteral("/arcade/sf3comp/sets"));
        const QString copy = recomp::copyPath(sf3, dir.path(), QStringLiteral("tstreet3"));
        QCOMPARE(copy, dir.path() + QStringLiteral("/arcade/sf3comp/sets/tstreet3"));
        QVERIFY(!recomp::copyIsCurrent(*street, set, copy));
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), set, copy), QString());
        QStringList made = QDir(copy).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
        QStringList expected = streetFiles();
        expected.sort();
        QCOMPARE(made, expected);
        for (const QString &name : streetFiles())
            QCOMPARE(contents(copy + QLatin1Char('/') + name), romData(name));
        QVERIFY(QFileInfo(copy + QStringLiteral(".source")).isFile());
        QVERIFY(recomp::copyIsCurrent(*street, set, copy));
        // As its programs see it: a folder, whole.
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), copy, reads);
        QVERIFY2(verdict.ok && !verdict.copy, qPrintable(verdict.problem));
        // The set changed: no longer current. One a file of which is
        // another dump: not made, the one before left as it was, nothing of
        // the new one left.
        writeSet7z(set, streetFiles(), QStringLiteral("ts3-simm3.0"));
        QVERIFY(!recomp::copyIsCurrent(*street, set, copy));
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), set, copy), QStringLiteral("Missing file: ts3-simm3.0"));
        QVERIFY(!QFileInfo::exists(recomp::copiesFolder(sf3, dir.path()) + QStringLiteral("/.tstreet3.part")));
        QCOMPARE(contents(copy + QStringLiteral("/ts3-simm3.0")), romData(QStringLiteral("ts3-simm3.0")));
        // Whole again: made again, current.
        writeSet7z(set, streetFiles());
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), set, copy), QString());
        QVERIFY(recomp::copyIsCurrent(*street, set, copy));
        // Its .source gone (a copy cut short before it was written): not
        // current.
        QFile::remove(copy + QStringLiteral(".source"));
        QVERIFY(!recomp::copyIsCurrent(*street, set, copy));
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), set, copy), QString());

        // A clone's: its own file in its 7z, the rest in its parent's 7z
        // beside it.
        const QString clone = games + QStringLiteral("/clone/tstreet3.7z");
        writeSet7z(clone, { "ts3.u2" });
        writeSet7z(games + QStringLiteral("/clone/tstreet.7z"), { "ts3-simm1.0", "ts3-simm3.0" });
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), clone, reads);
        QVERIFY2(verdict.ok && verdict.copy, qPrintable(verdict.problem));
        const QString cloneCopy = dir.path() + QStringLiteral("/clone-copy/tstreet3");
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), clone, cloneCopy), QString());
        QCOMPARE(QDir(cloneCopy).entryList(QDir::Files, QDir::Name), expected);
        // A folder set whose parent's files are in a 7z inside it.
        const QString inside = games + QStringLiteral("/inside/tstreet3");
        writeSetFolder(inside, { "ts3.u2" });
        writeSet7z(inside + QStringLiteral("/tstreet.7z"), { "ts3-simm1.0", "ts3-simm3.0" });
        verdict = recomp::checkSet(*street, QStringLiteral("tstreet3"), inside, reads);
        QVERIFY2(verdict.ok && verdict.copy, qPrintable(verdict.problem));
        const QString insideCopy = dir.path() + QStringLiteral("/inside-copy/tstreet3");
        QCOMPARE(recomp::makeCopy(*street, QStringLiteral("tstreet3"), inside, insideCopy), QString());
        QCOMPARE(QDir(insideCopy).entryList(QDir::Files, QDir::Name), expected);

        // The copies no set needs taken away, with what made them, and one
        // cut short; the one kept as it is.
        const QString copies = recomp::copiesFolder(sf3, dir.path());
        writeSetFolder(copies + QStringLiteral("/tgone"), { "ts3.u2" });
        writeFile(copies + QStringLiteral("/tgone.source"), "{}");
        writeFile(copies + QStringLiteral("/.tcut.part/ts3.u2"), "half");
        writeFile(copies + QStringLiteral("/tlost.source"), "{}");
        recomp::dropCopies(copies, { QStringLiteral("tstreet3") });
        QCOMPARE(QDir(copies).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name),
                 QStringList({ "tstreet3", "tstreet3.source" }));
        QVERIFY(recomp::copyIsCurrent(*street, set, copy));
        recomp::dropCopies(copies, {});
        QVERIFY(QDir(copies).isEmpty());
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
            QVERIFY(!arcade.recompInstalled(kCps2));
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
            QVERIFY(!QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-cps2recomp-check.json")));

            // Installed (as a download ends): in use at once.
            setup.install();
            QSignalSpy changed(&arcade, &ArcadeBackend::gamesChanged);
            arcade.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(arcade.recompVerdict(kCps2, QStringLiteral("tfightu")) && !arcade.recompChecking(kCps2), 10000);
            QVERIFY(!changed.isEmpty());
            QVERIFY(arcade.recompInstalled(kCps2));
            QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
            // Japan's set: its own program and key, the rest from the USA
            // set's zip beside it, as the program looks there.
            QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightj")));
            QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tbrawl")));
            QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("galaga")));
            QCOMPARE(arcade.recompVerdict(kCps2, QStringLiteral("galaga")), nullptr);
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
                        .startsWith(QStringLiteral("CPS-2 Recomp: tb.7a is not the file its program is made from")));
            QCOMPARE(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("engineName")).toString(),
                     QStringLiteral("CPS-2 Recomp"));
            QVERIFY(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("recompEngine")).toBool());
            QVERIFY(!arcade.gameDetails(QStringLiteral("tbrawl")).value(QStringLiteral("recompEngine")).toBool());
            QCOMPARE(arcade.engineName(QStringLiteral("mame")), QStringLiteral("MAME"));
            QCOMPARE(arcade.engineName(QStringLiteral("fbneo")), QStringLiteral("FinalBurn Neo"));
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
            QVariantMap info = arcade.recompInfo(kCps2);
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
        const QString kept = setup.data.path() + QStringLiteral("/arcade/recomp-cps2recomp-check.json");
        QVERIFY(QFileInfo::exists(kept));
        QVERIFY(contents(kept).contains("\"tfightu\""));
        writeSetFolder(setup.games + QStringLiteral("/tbrawl"), { "tb.7a" });
        {
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
            connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
            readAll(arcade);
            QTRY_VERIFY_WITH_TIMEOUT(arcade.recompVerdict(kCps2, QStringLiteral("tbrawl")), 10000);
            QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tbrawl")));
            QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
            // The choices kept through the start: MAME, and CPS-2 Recomp
            // now that it plays the set.
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("cps2recomp"));
            // Settings' page counts what the version here plays: a set whose
            // game it has no program for passed its check, and isn't counted.
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("games")).toInt(), 3);
            QVERIFY(QFile::remove(recomp::programPath(cps2(), setup.folder, QStringLiteral("linux-x86_64"),
                                                      QStringLiteral("brawler"))));
            readAll(arcade);
            QVERIFY(arcade.recompVerdict(kCps2, QStringLiteral("tbrawl"))->ok);
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("games")).toInt(), 2);
            QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("failed")).toInt(), 0);
            // Taken away: nothing of it after.
            arcade.removeRecomp(kCps2);
            QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
            QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tfightj")));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightj")), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("mame"));
            QVERIFY(!ids(arcade.filters()).contains(QStringLiteral("cps2recomp")));
            QVERIFY(!ids(arcade.engineChoices(QStringLiteral("tbrawl"))).contains(QStringLiteral("cps2recomp")));
        }
    }

    // Online High Scores, Online Play and LAN Play, which have Auto play a
    // game of MAME's in FinalBurn Neo: one a recomp engine plays stays in it,
    // FinalBurn Neo's, and so with achievements, once that is chosen for it.
    void onlineSettingsKeepEngine() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        const QString data = setup.data.path();
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        writeFile(data + QStringLiteral("/bin/retroarch"), "#!/bin/sh\nexit 0\n");
        QFile::setPermissions(data + QStringLiteral("/bin/retroarch"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        writeFile(libretro::downloadedCore(data));
        writeFile(libretro::downloadedDat(data),
                  "<datafile><game name=\"tfightu\"><description>Test Fighter</description></game>"
                  "<game name=\"galaga\"><description>Galaga</description></game></datafile>");
        ArcadeBackend arcade(data, data, nullptr, nullptr);
        readAll(arcade);
        QVERIFY(arcade.fbneoReady());
        const QString module = QStringLiteral("com.osdos.arcade");
        const QString fighter = QStringLiteral("tfightu");
        const std::pair<const char *, const char *> settings[] = { { "online_high_scores", "RetroAchievements" },
                                                                   { "online_play", "On" }, { "lan_play", "On" } };
        for (const auto &[key, on] : settings) {
            QCOMPARE(arcade.engineOf(QStringLiteral("galaga")), QStringLiteral("mame"));
            arcade.onSettingChanged(module, QLatin1String(key), QLatin1String(on));
            QCOMPARE(arcade.engineOf(QStringLiteral("galaga")), QStringLiteral("fbneo"));
            QCOMPARE(arcade.engineOf(fighter), kCps2);
            arcade.onSettingChanged(module, QStringLiteral("engines"), QVariantMap{ { fighter, QStringLiteral("fbneo") } });
            QCOMPARE(arcade.engineOf(fighter), QStringLiteral("fbneo"));
            arcade.onSettingChanged(module, QStringLiteral("engines"), QVariantMap());
            arcade.onSettingChanged(module, QLatin1String(key), QStringLiteral("Off"));
        }
    }

    // As the folder has been read, whether a recomp engine plays a set is
    // still awaited, which Play at Startup waits for, until its check ends;
    // not for one it doesn't know, nor where MAME was chosen.
    void awaitedChecks() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tfightj.zip"), { "tfj.03", "tfightj.key" });
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        // The second time with what the first one's check said kept.
        for (int start = 0; start < 2; ++start) {
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), nullptr, nullptr);
            arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("engines"),
                                    QVariantMap{ { QStringLiteral("tfightj"), QStringLiteral("mame") } });
            QStringList awaited;
            int reads = 0;
            connect(&arcade, &ArcadeBackend::readingChanged, &arcade, [&] {
                if (arcade.reading() || reads++ > 0)
                    return;
                for (const char *set : { "tfightu", "tfightj", "galaga" }) {
                    if (arcade.recompAwaited(QLatin1String(set)))
                        awaited << QLatin1String(set);
                }
            });
            bool plays = false;
            connect(&arcade, &ArcadeBackend::recompChanged, &arcade, [&] {
                plays = plays || (!arcade.recompAwaited(QStringLiteral("tfightu"))
                                  && arcade.engineOf(QStringLiteral("tfightu")) == kCps2);
            });
            readAll(arcade);
            QTRY_VERIFY(plays);
            QCOMPARE(awaited, QStringList({ "tfightu" }));
        }
    }

    // No MAME, and a folder of games CPS-2 Recomp plays: nothing is in the
    // way, neither while its check of them is under way nor for the parent's
    // set one of them is read with; a game it doesn't play needs MAME.
    void withoutMame() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        if (!mame::programPath(QStringLiteral("/nowhere")).isEmpty())
            QSKIP("a MAME is installed here");
        Setup setup(true);
        QVERIFY(QFile::remove(setup.data.path() + QStringLiteral("/bin/mame")));
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tfight.zip"), { "tf.05" });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        QSignalSpy problem(&arcade, &ArcadeBackend::problemChanged);
        readAll(arcade);
        QTRY_COMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("cps2recomp"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfight")), QStringLiteral("mame"));
        QCOMPARE(problem.size(), 0);
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        readAll(arcade);
        QTRY_COMPARE(arcade.problem(), QStringLiteral("MAME is not installed"));
        // One of its own whose files it doesn't have, once its check says so.
        QVERIFY(QFile::remove(setup.games + QStringLiteral("/galaga.zip")));
        writeSetZip(setup.games + QStringLiteral("/tbrawl.zip"), { "tb.7a" });
        readAll(arcade);
        QTRY_VERIFY(arcade.recompVerdict(kCps2, QStringLiteral("tbrawl")));
        QCOMPARE(arcade.problem(), QStringLiteral("MAME is not installed"));
    }

    // Why a program stopped, from its output: its own line, "<game>: why",
    // else its last but ALSA's, never what it says of its sets as it starts;
    // and a pad's Back and Start as PadHold reads them.
    void programOutput() {
        QCOMPARE(recomp::lastError(QStringLiteral("starting\nTest Fighter: the set has no tfu.03\nALSA lib x\n"),
                                   QStringLiteral("Test Fighter")),
                 QStringLiteral("the set has no tfu.03"));
        QCOMPARE(recomp::lastError(QStringLiteral("one\nsdl: no video device\nALSA lib y\n\n"), QStringLiteral("Test Fighter")),
                 QStringLiteral("sdl: no video device"));
        QCOMPARE(recomp::lastError(QString(), QStringLiteral("Test Fighter")), QString());
        // What it says of its sets as it starts is no reason: SDL's line
        // after them is, and with nothing after them, none.
        const QString notes = QStringLiteral("Test Fighter: the set tfight (Test Fighter (USA 950101))\n"
                                             "Test Fighter: the set tguest too (Test Guest (Europe 950202))\n"
                                             "Test Fighter: without tother (Test Other (Japan 950303)): there is no"
                                             " /games/tother\n");
        QCOMPARE(recomp::lastError(notes + QStringLiteral("SDL_Init: No connected displays found.\n"),
                                   QStringLiteral("Test Fighter")),
                 QStringLiteral("SDL_Init: No connected displays found."));
        QCOMPARE(recomp::lastError(notes, QStringLiteral("Test Fighter")), QString());
        // A pad's Back and Start as OSD/OS's SDL maps it, by its GUID; the
        // kernel's BTN_SELECT and BTN_START without a mapping; none for a
        // node with neither.
        const QString guid = PadHold::guidOf(3, 0x0079, 0x0006, 0x0110);
        QCOMPARE(guid, QStringLiteral("03000000790000000600000010010000"));
        const QList<int> generic{ BTN_TRIGGER, BTN_THUMB, BTN_THUMB2, BTN_TOP, BTN_TOP2, BTN_PINKIE,
                                  BTN_BASE, BTN_BASE2, BTN_BASE3, BTN_BASE4 };
        const QStringList mappings{ QStringLiteral("03000000790000000600000010010000,Generic USB Joystick,a:b2,b:b1,"
                                                   "back:b8,start:b9,platform:Linux") };
        QCOMPARE(PadHold::exitKeys(generic, guid, mappings), std::make_pair(int(BTN_BASE3), int(BTN_BASE4)));
        // Another version of the same pad: its mapping all the same.
        QCOMPARE(PadHold::exitKeys(generic, PadHold::guidOf(3, 0x0079, 0x0006, 0x0111), mappings),
                 std::make_pair(int(BTN_BASE3), int(BTN_BASE4)));
        QCOMPARE(PadHold::exitKeys(generic, PadHold::guidOf(3, 0x1234, 0x0006, 0x0110), mappings), std::make_pair(-1, -1));
        const QList<int> gamepad{ BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR, BTN_SELECT, BTN_START,
                                  BTN_MODE };
        QCOMPARE(PadHold::exitKeys(gamepad, PadHold::guidOf(3, 0x045e, 0x028e, 0x0114), {}),
                 std::make_pair(int(BTN_SELECT), int(BTN_START)));
        // A pad with a Start and no Back: its Start alone, by its mapping or
        // by the kernel's name.
        const QStringList noBack{ QStringLiteral("03000000790000000600000010010000,Generic USB Joystick,a:b2,b:b1,"
                                                 "start:b9,platform:Linux") };
        QCOMPARE(PadHold::exitKeys(generic, guid, noBack), std::make_pair(-1, int(BTN_BASE4)));
        QCOMPARE(PadHold::exitKeys({ BTN_SOUTH, BTN_EAST, BTN_START }, PadHold::guidOf(3, 0x1234, 0x0006, 0x0110), {}),
                 std::make_pair(-1, int(BTN_START)));
    }

    // A game in CPS-2 Recomp: its program, by the game's id, started with
    // the set's file and full screen and nothing of RetroArch's netplay, in
    // its folder, with the pads' variables; the screen handed over as for
    // MAME, Game's Own Mode on a Pi 5's 15 kHz output putting it on the
    // board's 224 lines at 59.637 Hz with osdos_keepmode.so preloaded, as it
    // is on a console with OSD/OS's SDL 3 without it; the
    // time it played counted, a set it refused saying why with no time
    // counted, a crash and a program that never started saying so, and
    // one whose program is gone refused before anything starts.
    void launch() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        const QString program = recomp::programPath(cps2(), setup.folder, QStringLiteral("linux-x86_64"), QStringLiteral("fighter"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        // A console: no display server. The package's prefix the test's,
        // without OSD/OS's SDL 3 at first. ALSA's cards the test's (none
        // listed: a machine whose cards aren't known, which may play).
        const QByteArray display = qgetenv("DISPLAY");
        const QByteArray wayland = qgetenv("WAYLAND_DISPLAY");
        const QByteArray pulse = qgetenv("PULSE_SERVER");
        const QByteArray xdg = qgetenv("XDG_RUNTIME_DIR");
        qunsetenv("DISPLAY");
        qunsetenv("WAYLAND_DISPLAY");
        qputenv("OSDOS_ASOUND_DIR", (setup.data.path() + QStringLiteral("/asound")).toUtf8());
        libretro::setPackagePrefix(setup.data.path() + QStringLiteral("/prefix"));
        const auto unset = qScopeGuard([display, wayland, pulse, xdg] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
            qunsetenv("OSDOS_ASOUND_DIR");
            if (!display.isEmpty())
                qputenv("DISPLAY", display);
            if (!wayland.isEmpty())
                qputenv("WAYLAND_DISPLAY", wayland);
            if (!pulse.isNull())
                qputenv("PULSE_SERVER", pulse);
            if (xdg.isNull())
                qunsetenv("XDG_RUNTIME_DIR");
            else
                qputenv("XDG_RUNTIME_DIR", xdg);
            libretro::setPackagePrefix(QString());
        });
        DisplayHandoff handoff;
        QStringList asked;
        handoff.setModeSetter([&](const modetest::ModeLine &m, QString *) {
            asked << QString::fromStdString(modetest::describe(m));
            return true;
        });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, &handoff);
        connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
        readAll(arcade);
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        const auto play = [&](const char *mode) {
            QFile::remove(log);
            finished.clear();
            qputenv("RECOMP_MODE", mode);
            const bool started = arcade.play(QStringLiteral("tfightu"), 3);
            if (started)
                [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
            return started;
        };

        QCOMPARE(arcade.wayBack(QStringLiteral("cps2recomp")), QStringLiteral("hold"));
        QCOMPARE(arcade.wayBack(QStringLiteral("mame")), QStringLiteral("together"));
        QCOMPARE(arcade.wayBack(QStringLiteral("fbneo")), QStringLiteral("together"));

        // Played: its arguments, folder and environment; a second played.
        // Its EEPROM and settings in the folder its launcher keeps for the
        // game, made first, as the programs make none.
        const QString kept = setup.folder + QStringLiteral("/user/Test Fighter");
        const QString args = QStringLiteral("args --rom %1/tfightu.zip --eeprom %2/saves/eeprom.bin "
                                            "--settings %2/settings.ini --fullscreen")
                                 .arg(setup.games, kept);
        QVERIFY(!QFileInfo::exists(kept));
        QVERIFY(play(""));
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(finished.first().at(2).toString(), QString());
        QVERIFY(QFileInfo(kept + QStringLiteral("/saves")).isDir());
        QStringList lines = linesOf(log);
        QCOMPARE(lines.value(0), args);
        QCOMPARE(lines.value(1), QStringLiteral("cwd %1").arg(setup.folder));
        QCOMPARE(lines.value(2), QStringLiteral("preload "));
        QCOMPARE(lines.value(3), QStringLiteral("labels 0"));
        QCOMPARE(lines.value(4), QStringLiteral("sdl none none"));   // no SDL 3 of OSD/OS's: its own
        QCOMPARE(lines.value(5), QStringLiteral("audio none"));
        // Its in-game menu as its own (player 1's Select / OK unknown, no
        // JAMMA stick), and SDL 3's HIDAPI drivers that SDL 2 hasn't got
        // off, so that it finds each player's pad by the GUID written.
        QCOMPARE(lines.value(6), QStringLiteral("menu none none"));
        QCOMPARE(lines.value(7), QStringLiteral("pads 0 0"));
        QCOMPARE(lines.value(8), QStringLiteral("end"));
        QVERIFY(!handoff.held());
        QCOMPARE(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("playTime")).toLongLong(), 1);
        QVERIFY(arcade.played());

        // Refused: why, as it said; no time counted. (Where OSD/OS's SDL 2
        // is sdl2-compat, it knows the pads by SDL 3's drivers itself: they
        // stay on.)
        controllers::setSdl2OnSdl3(true);
        QVERIFY(play("refuse"));
        controllers::setSdl2OnSdl3(false);
        QCOMPARE(linesOf(log).value(7), QStringLiteral("pads none none"));
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("failed"));
        QCOMPARE(finished.first().at(2).toString(),
                 QStringLiteral("CPS-2 Recomp stopped: the set has no tfu.03 (CRC32 0000abcd)\n"
                                "Choose MAME for the game in its options"));
        QCOMPARE(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("playTime")).toLongLong(), 1);
        // A crash.
        QVERIFY(play("crash"));
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("failed"));
        QCOMPARE(finished.first().at(2).toString(), QStringLiteral("CPS-2 Recomp closed unexpectedly (signal 11)\n"
                                                                   "Choose MAME for the game in its options"));
        // A program that can't be run: it never started.
        writeFile(program, QByteArray("\x01\x02 not a program", 17));
        QVERIFY(play(""));
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("failed_to_start"));
        QCOMPARE(finished.first().at(2).toString(), QStringLiteral("CPS-2 Recomp's program did not start\n"
                                                                   "Choose MAME for the game in its options"));
        // And with no MAME: its programs downloaded again.
        const QString mame = setup.data.path() + QStringLiteral("/bin/mame");
        if (mame::programPath(QStringLiteral("/nowhere")).isEmpty()) {
            QVERIFY(QFile::rename(mame, mame + QStringLiteral(".off")));
            QVERIFY(play(""));
            QCOMPARE(finished.first().at(2).toString(), QStringLiteral("CPS-2 Recomp's program did not start\n"
                                                                       "Download it again in Settings → Arcade → CPS-2 Recomp"));
            QVERIFY(QFile::rename(mame + QStringLiteral(".off"), mame));
        }
        QCOMPARE(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("playTime")).toLongLong(), 1);
        // Gone, as from an engine of a version that hasn't the game: MAME
        // plays it on Auto, and in the engine chosen too.
        QFile::remove(program);
        arcade.refresh();
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
        QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
        QVERIFY(!arcade.running());
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        // A game whose engine is MAME plays as ever, the program not asked.
        arcade.setEngine(QStringLiteral("tfightu"), QStringLiteral("mame"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
        arcade.setEngine(QStringLiteral("tfightu"), QStringLiteral("auto"));

        // Game's Own Mode on a Pi 5's 15 kHz output: the board's 224 lines
        // at its 59.637 Hz, set before the program starts, which is
        // preloaded with what keeps it; its arguments the same, and the
        // arcade monitor's CRT output (the board's lines one for one, its
        // compact menu). And OSD/OS's SDL 3 in the package's library
        // folder: the program's SDL pointed at it, on KMS/DRM.
        const QString sdl = setup.data.path() + QStringLiteral("/prefix/lib/osdos/libSDL3.so.0");
        writeFile(sdl, "a stand-in library\n");
        arcade.setBoard(board::Family::Pi5);
        arcade.setMonitor(QString::fromLatin1(modetest::kArcade15));
        arcade.setKeepModeLibrary(QStringLiteral(KEEPMODE_LIBRARY));
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("own_video_mode"), QStringLiteral("ON"));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
            "^\\[Arcade\\] Game's own mode for tfightu in CPS-2 Recomp: 1920x224 .* asked for, from its 384x224 at 59\\.637405 Hz$")));
        QVERIFY(play(""));
        QCOMPARE(asked.size(), 1);
        QVERIFY2(asked.first().startsWith(QStringLiteral("1920x224 ")) && asked.first().contains(QStringLiteral("59.64 Hz")),
                 qPrintable(asked.first()));
        lines = linesOf(log);
        // (on a Pi's console its Shader off, before the arcade monitor)
        QCOMPARE(lines.value(0), args + QStringLiteral(" --features -display_shader,crt_output=2"));
        QCOMPARE(lines.value(2), QStringLiteral("preload ") + QStringLiteral(KEEPMODE_LIBRARY));
        QCOMPARE(lines.value(4), QStringLiteral("sdl %1 kmsdrm").arg(QFileInfo(sdl).canonicalFilePath()));
        QVERIFY(!handoff.held() && !handoff.modeSet());
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("own_video_mode"), QStringLiteral("OFF"));
        // Without it, on the console with OSD/OS's SDL 3: the mode the screen
        // is on kept all the same, none set, the library preloaded once;
        // its Shader off.
        QVERIFY(play(""));
        QCOMPARE(asked.size(), 1);
        lines = linesOf(log);
        QCOMPARE(lines.value(0), args + QStringLiteral(" --features -display_shader"));
        QCOMPARE(lines.value(2), QStringLiteral("preload ") + QStringLiteral(KEEPMODE_LIBRARY));
        QCOMPARE(lines.value(4), QStringLiteral("sdl %1 kmsdrm").arg(QFileInfo(sdl).canonicalFilePath()));
        // On another machine's console the Shader as its menu has it.
        arcade.setBoard(board::Family::Other);
        QVERIFY(play(""));
        lines = linesOf(log);
        QCOMPARE(lines.value(0), args);
        QCOMPARE(lines.value(4), QStringLiteral("sdl %1 kmsdrm").arg(QFileInfo(sdl).canonicalFilePath()));

        // Player 1's Game Buttons in the game's settings (Fighting 6's
        // row, the game a fighter of six), as the program reads them.
        controllers::ArcadeBinds fighting;
        fighting.mame = QStringList(controllers::kArcadeInputs, QStringLiteral("BUTTON1"));
        fighting.sdl = QStringList({ "x", "y", "rightshoulder", "a", "b", "righttrigger+", "", "", "back", "start" });
        controllers::setPlayerArcade({ fighting });
        const auto noArcade = qScopeGuard([] { controllers::setPlayerArcade({}); });
        QVERIFY(play(""));
        QVERIFY2(contents(kept + QStringLiteral("/settings.ini"))
                     .contains("[gamepad1]\ncoin = back\nhk = righttrigger\nhp = rightshoulder\nlk = a\nlp = x\n"
                               "mk = b\nmp = y\nstart = start\n"),
                 contents(kept + QStringLiteral("/settings.ini")).constData());
        // Engine's: the program's own again. A keyboard's keys, MAME's,
        // either way.
        controllers::setPlayerArcade({});
        QVERIFY(play(""));
        const QByteArray engines = contents(kept + QStringLiteral("/settings.ini"));
        QVERIFY2(!engines.contains("lp = x") && !engines.contains("= back"), engines.constData());
        QVERIFY2(engines.contains("\nlp = Left Ctrl\n") && engines.contains("[keyboard4]\n"), engines.constData());

        // Player 1's Select / OK on the right face button, and a player on
        // a JAMMA stick: the menu confirms with that button, and turns its
        // tabs elsewhere than on the stick's Buttons 5 and 6.
        arcade.setMenuSelect({ QStringLiteral("b") });
        controllers::setPlayerEnvironment({ { QStringLiteral("OSDOS_PLAYER2_GUID"), QStringLiteral("0600aaaa") },
                                            { QStringLiteral("OSDOS_PLAYER2_NAME"), QStringLiteral("OSD/OS JAMMA P2") } });
        QVERIFY(play(""));
        QCOMPARE(linesOf(log).value(6), QStringLiteral("menu east 0"));
        controllers::setPlayerEnvironment({});
        arcade.setMenuSelect({});

        // A TV's tube at 720 x 480, whose pixels aren't square: the picture
        // over the whole screen, which the glass shows 4:3. Square pixels:
        // the menu's own choice; Fit to Screen: the whole screen there too.
        const QString filled = args + QStringLiteral(" --features display_shape=2");
        arcade.setScreen(true, QSize(720, 480), 59.94);
        QVERIFY(play(""));
        QCOMPARE(linesOf(log).value(0), filled);
        arcade.setScreen(false, QSize(1920, 1080), 60);
        QVERIFY(play(""));
        QCOMPARE(linesOf(log).value(0), args);
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("game_picture"), QStringLiteral("Fit to Screen"));
        QVERIFY(play(""));
        QCOMPARE(linesOf(log).value(0), filled);
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("game_picture"), QStringLiteral("Original"));
        // No sound card that can play, nor a sound server: SDL's dummy
        // driver, as MAME's -sound none.
        {
            QTemporaryDir runtime;
            QVERIFY(runtime.isValid());
            writeFile(setup.data.path() + QStringLiteral("/asound/cards"), "--- no soundcards ---\n");
            qunsetenv("PULSE_SERVER");
            qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
            QVERIFY(play(""));
            QCOMPARE(linesOf(log).value(5), QStringLiteral("audio dummy"));
            QFile::remove(setup.data.path() + QStringLiteral("/asound/cards"));
            if (!pulse.isNull())
                qputenv("PULSE_SERVER", pulse);
            if (xdg.isNull())
                qunsetenv("XDG_RUNTIME_DIR");
            else
                qputenv("XDG_RUNTIME_DIR", xdg);
        }
    }

    // Two recomp projects installed side by side (a second row of the
    // test's own, its pins CPS-2 Recomp's): a set both play goes to the
    // first in the projects' order on Auto, the other chosen for it kept; a
    // set only the second plays goes to it; each has its own list, page and
    // check file; and the second taken away leaves the first as it was, a
    // game chosen for the second going to Auto again.
    void twoProjects() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        QJsonObject second = QJsonDocument::fromJson(projectsJson()).object().value(QLatin1String("projects")).toArray()
                                 .first().toObject();
        second.insert(QStringLiteral("id"), QStringLiteral("testrecomp"));
        second.insert(QStringLiteral("name"), QStringLiteral("Test Recomp"));
        second.insert(QStringLiteral("archive"), QStringLiteral("TestRecomp"));
        second.insert(QStringLiteral("launcher"), QStringLiteral("testrecomp-launcher"));
        second.insert(QStringLiteral("romOption"), QStringLiteral("--roms"));
        second.insert(QStringLiteral("sets"), QStringLiteral("test-recomp-sets.json"));
        // CPS-2 Recomp's row and the test's, the other projects of the app
        // left out.
        QJsonArray rows{ QJsonDocument::fromJson(projectsJson()).object().value(QLatin1String("projects")).toArray()
                             .first() };
        rows << second;
        writeProjects(setup.data.path(), QJsonDocument(QJsonObject{ { "projects", rows } }).toJson());
        // CPS-2 Recomp's list: the fighter alone; the second's: both games.
        writeCheckCatalog(setup.data.path(), QStringLiteral("recomp-sets.json"), true, false);
        writeCheckCatalog(setup.data.path(), QStringLiteral("test-recomp-sets.json"));
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetFolder(setup.games + QStringLiteral("/tbrawl"), brawlerFiles());
        writeFile(setup.games + QStringLiteral("/galaga.zip"));
        const QString test = QStringLiteral("testrecomp");
        const recomp::Project testProject = recomp::readProjects(setup.data.path()
                                                                 + QStringLiteral("/modules/arcade/recomp-projects.json")).value(1);
        QCOMPARE(testProject.id, test);
        const QString testFolder = recomp::installFolder(testProject, setup.data.path());
        QCOMPARE(testFolder, setup.data.path() + QStringLiteral("/arcade/testrecomp"));
        placeEngine(setup.data.path(), testProject, QStringLiteral("linux-x86_64"));
        const QString program = recomp::programPath(testProject, testFolder, QStringLiteral("linux-x86_64"),
                                                    QStringLiteral("brawler"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });

        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
        readAll(arcade);
        QStringList order;
        for (const recomp::Project &project : arcade.recompProjects())
            order << project.id;
        QCOMPARE(order, QStringList({ kCps2, test }));
        QVERIFY(arcade.recompInstalled(kCps2) && arcade.recompInstalled(test));
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QVERIFY(arcade.recompPlays(test, QStringLiteral("tfightu")));
        QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tbrawl")));
        QVERIFY(arcade.recompPlays(test, QStringLiteral("tbrawl")));
        QCOMPARE(arcade.recompFor(QStringLiteral("tfightu")), kCps2);
        QCOMPARE(arcade.recompFor(QStringLiteral("tbrawl")), test);
        QCOMPARE(arcade.recompFor(QStringLiteral("galaga")), QString());
        // Auto: the first that plays it.
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), test);
        QCOMPARE(arcade.engineOf(QStringLiteral("galaga")), QStringLiteral("mame"));
        QVariantList choices = arcade.engineChoices(QStringLiteral("tfightu"));
        QCOMPARE(ids(choices), QStringList({ "auto", "mame", kCps2, test }));
        QCOMPARE(choices.at(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Auto (CPS-2 Recomp)"));
        QCOMPARE(choices.at(3).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Test Recomp"));
        choices = arcade.engineChoices(QStringLiteral("tbrawl"));
        QCOMPARE(ids(choices), QStringList({ "auto", "mame", test }));
        QCOMPARE(choices.at(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("Auto (Test Recomp)"));
        // The second chosen for the set both play: kept.
        arcade.setEngine(QStringLiteral("tfightu"), test);
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), test);
        QVERIFY(arcade.engineChoices(QStringLiteral("tfightu")).at(3).toMap().value(QStringLiteral("current")).toBool());
        QCOMPARE(arcade.wayBack(test), arcade.wayBack(kCps2));
        QCOMPARE(arcade.engineName(test), QStringLiteral("Test Recomp"));
        // Each its own list, named for it, its own folder in the tree, its
        // own page and check file.
        QStringList named;
        for (const QVariant &f : arcade.filters()) {
            const QVariantMap filter = f.toMap();
            if (filter.value(QStringLiteral("id")) == kCps2 || filter.value(QStringLiteral("id")) == test)
                named << filter.value(QStringLiteral("name")).toString() + QLatin1Char(' ')
                             + filter.value(QStringLiteral("count")).toString();
        }
        QCOMPARE(named, QStringList({ "CPS-2 Recomp 1", "Test Recomp 2" }));
        QCOMPARE(ids(arcade.filterGames(test, 0, 10), "set"), QStringList({ "tbrawl", "tfightu" }));
        QCOMPARE(ids(arcade.requestEntries(test).toList(), "game"), QStringList({ "tbrawl", "tfightu" }));
        QVERIFY(ids(arcade.requestEntries(QStringLiteral("top")).toList(), "path").contains(test));
        QCOMPARE(arcade.recompInfo(test).value(QStringLiteral("name")).toString(), QStringLiteral("Test Recomp"));
        QCOMPARE(arcade.recompInfo(test).value(QStringLiteral("games")).toInt(), 2);
        QCOMPARE(arcade.recompInfo(kCps2).value(QStringLiteral("games")).toInt(), 1);
        QVERIFY(QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-cps2recomp-check.json")));
        QVERIFY(QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-testrecomp-check.json")));
        QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
        arcade.machineCapabilities();
        QVERIFY(options.value(0).value(1).toStringList().contains(QStringLiteral("recomp_cps2recomp")));
        QVERIFY(options.value(0).value(1).toStringList().contains(QStringLiteral("recomp_testrecomp")));

        // Its game started in its program with its own ROM option.
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY(arcade.play(QStringLiteral("tbrawl")));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tbrawl --eeprom %2/saves/eeprom.bin --settings %2/settings.ini --fullscreen")
                     .arg(setup.games, testFolder + QStringLiteral("/user/Test Brawler")));
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(testFolder));

        // The second taken away: the first as it was, the game chosen for
        // the second on Auto again.
        arcade.removeRecomp(test);
        QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade, test), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
        QVERIFY(!QFileInfo::exists(testFolder));
        QVERIFY(QFileInfo::exists(setup.folder));
        QVERIFY(!arcade.recompInstalled(test));
        QVERIFY(arcade.recompInstalled(kCps2));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        QCOMPARE(arcade.engineOf(QStringLiteral("tbrawl")), QStringLiteral("mame"));
        QCOMPARE(ids(arcade.engineChoices(QStringLiteral("tfightu"))), QStringList({ "auto", "mame", kCps2 }));
        QVERIFY(!ids(arcade.filters()).contains(test));
        QVERIFY(ids(arcade.filters()).contains(kCps2));
    }

    // SF3comp and Spelunkomp installed beside CPS-2 Recomp, the app's own
    // rows with lists of the test's: each plays its own game, which goes to
    // it on Auto; each has its filter with its game, its page and check
    // file, and its capability; each game's program is started with its own
    // project's option for the set (Spelunkomp's --roms) and full screen, in
    // its own folder; and on Game's Own Mode the CPS-3 game is on the board's
    // 224 lines at its 59.599 Hz, the CV1000 one, its screen turned as its
    // list says, on the display output's mode.
    void siblingsPlay() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        writeSiblingCatalogs(setup.data.path());
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tstreet3.zip"), streetFiles());
        writeSetZip(setup.games + QStringLiteral("/tshoot.zip"), shooterFiles());
        const QString sf3 = QStringLiteral("sf3comp");
        const QString cave = QStringLiteral("spelunkomp");
        const QString system = QStringLiteral("linux-x86_64");
        QHash<QString, QString> folders;
        for (const auto &[id, game] : { std::pair{ sf3, QStringLiteral("street") }, std::pair{ cave, QStringLiteral("shooter") } }) {
            const recomp::Project project = projectOf(id);
            QCOMPARE(project.id, id);
            const QString folder = recomp::installFolder(project, setup.data.path());
            folders.insert(id, folder);
            writeFile(recomp::launcherPath(project, folder, system), "a stand-in launcher\n");
            const QString program = recomp::programPath(project, folder, system, game);
            writeFile(program, kFakeProgram);
            QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const QByteArray display = qgetenv("DISPLAY");
        const QByteArray wayland = qgetenv("WAYLAND_DISPLAY");
        qunsetenv("DISPLAY");
        qunsetenv("WAYLAND_DISPLAY");
        const auto unset = qScopeGuard([display, wayland] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
            if (!display.isEmpty())
                qputenv("DISPLAY", display);
            if (!wayland.isEmpty())
                qputenv("WAYLAND_DISPLAY", wayland);
        });
        DisplayHandoff handoff;
        QStringList asked;
        const auto kernel = [&asked](const modetest::ModeLine &m, QString *) {
            asked << QString::fromStdString(modetest::describe(m));
            return true;
        };
        handoff.setModeSetter(kernel);
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, &handoff);
        connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
        readAll(arcade);

        QStringList order;
        for (const recomp::Project &project : arcade.recompProjects())
            order << project.id;
        QCOMPARE(order, QStringList({ kCps2, sf3, cave, QStringLiteral("neogecomp"), QStringLiteral("tadprograms") }));
        for (const QString &id : { kCps2, sf3, cave })
            QVERIFY2(arcade.recompInstalled(id), qPrintable(id));
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QVERIFY(arcade.recompPlays(sf3, QStringLiteral("tstreet3")));
        QVERIFY(arcade.recompPlays(cave, QStringLiteral("tshoot")));
        QVERIFY(!arcade.recompPlays(sf3, QStringLiteral("tshoot")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        QCOMPARE(arcade.engineChoices(QStringLiteral("tshoot")).at(0).toMap().value(QStringLiteral("label")).toString(),
                 QStringLiteral("Auto (Spelunkomp)"));
        QCOMPARE(arcade.engineName(sf3), QStringLiteral("SF3comp"));
        QCOMPARE(arcade.wayBack(sf3), QStringLiteral("hold"));
        QCOMPARE(arcade.wayBack(cave), QStringLiteral("hold"));
        // Each its own filter, with its game.
        QStringList named;
        for (const QVariant &f : arcade.filters()) {
            const QVariantMap filter = f.toMap();
            if (QStringList({ kCps2, sf3, cave }).contains(filter.value(QStringLiteral("id")).toString()))
                named << filter.value(QStringLiteral("name")).toString() + QLatin1Char(' ')
                             + filter.value(QStringLiteral("count")).toString();
        }
        QCOMPARE(named, QStringList({ "CPS-2 Recomp 1", "SF3comp 1", "Spelunkomp 1" }));
        QCOMPARE(ids(arcade.filterGames(sf3, 0, 10), "set"), QStringList({ "tstreet3" }));
        QCOMPARE(ids(arcade.filterGames(cave, 0, 10), "set"), QStringList({ "tshoot" }));
        QCOMPARE(arcade.recompInfo(sf3).value(QStringLiteral("games")).toInt(), 1);
        QCOMPARE(arcade.recompInfo(cave).value(QStringLiteral("games")).toInt(), 1);
        QVERIFY(QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-sf3comp-check.json")));
        QVERIFY(QFileInfo::exists(setup.data.path() + QStringLiteral("/arcade/recomp-spelunkomp-check.json")));
        QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
        arcade.machineCapabilities();
        const QStringList capabilities = options.value(0).value(1).toStringList();
        for (const char *name : { "recomp_cps2recomp", "recomp_sf3comp", "recomp_spelunkomp" })
            QVERIFY2(capabilities.contains(QLatin1String(name)), name);

        // Each game in its program, with its project's option for the set.
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        const auto play = [&](const QString &set) {
            QFile::remove(log);
            finished.clear();
            if (!arcade.play(set))
                return false;
            [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
            return finished.first().at(1).toString() == QLatin1String("ok");
        };
        // Spelunkomp's settings and saves (its high scores, board settings,
        // menu choices and save states), SF3comp's EEPROM and settings, in
        // the folder each one's launcher keeps for the game.
        const QString shooterData = folders.value(cave) + QStringLiteral("/user/Test Shooter");
        const QString streetData = folders.value(sf3) + QStringLiteral("/user/Test Street III");
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tshoot.zip --settings %2/settings.ini --saves %2/saves --fullscreen")
                     .arg(setup.games, shooterData));
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(folders.value(cave)));
        QVERIFY(QFileInfo(shooterData + QStringLiteral("/saves")).isDir());
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen")
                     .arg(setup.games, streetData));
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(folders.value(sf3)));
        QVERIFY(QFileInfo(streetData + QStringLiteral("/saves")).isDir());

        // Spelunkomp's vertical game stood up on a screen of 240 lines and
        // 1920 columns, which its programs draw on as though they were
        // square: MAME's on Auto. In Spelunkomp where it is chosen, its
        // picture's 320 lines fitted to the 240 (Fill the window), where
        // its programs' Whole pixels would show its middle alone; nothing
        // on a screen of 480. A game across keeps its shape there, its
        // program told of the arcade monitor, unless the screen's rate is
        // another's. (Told of it with OSD/OS's SDL 3 in the package's
        // library folder, which draws on the console.)
        writeFile(setup.data.path() + QStringLiteral("/prefix/lib/osdos/libSDL3.so.0"), "a stand-in library\n");
        libretro::setPackagePrefix(setup.data.path() + QStringLiteral("/prefix"));
        const auto prefix = qScopeGuard([] { libretro::setPackagePrefix(QString()); });
        arcade.setScreen(true, QSize(1920, 240), 59.94);
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), QStringLiteral("mame"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen --features display_shape=2,crt_output=2")
                     .arg(setup.games, streetData));
        QVERIFY(asked.isEmpty());
        arcade.setEngine(QStringLiteral("tshoot"), cave);
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tshoot.zip --settings %2/settings.ini --saves %2/saves --fullscreen "
                                "--features scaling=1")
                     .arg(setup.games, shooterData));
        arcade.setScreen(true, QSize(720, 480), 59.94);
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tshoot.zip --settings %2/settings.ini --saves %2/saves --fullscreen")
                     .arg(setup.games, shooterData));
        arcade.setEngine(QStringLiteral("tshoot"), QStringLiteral("auto"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        arcade.setScreen(false, QSize(), 0);

        // Game's Own Mode on a Pi 5's 15 kHz output: the CPS-3's frame for
        // SF3comp's game, told of the arcade monitor; for Spelunkomp's
        // vertical game, stood up, the board's lines and rate on square
        // pixels, 320 across, its picture fitted to them and not told of
        // the arcade monitor (its programs would show it on its side).
        arcade.setBoard(board::Family::Pi5);
        arcade.setMonitor(QString::fromLatin1(modetest::kArcade15));
        arcade.setKeepModeLibrary(QStringLiteral(KEEPMODE_LIBRARY));
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("own_video_mode"), QStringLiteral("ON"));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
            "^\\[Arcade\\] Game's own mode for tstreet3 in SF3comp: 1920x224 .* asked for, from its 384x224 at 59\\.599491 Hz$")));
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(asked.size(), 1);
        QVERIFY2(asked.first().startsWith(QStringLiteral("1920x224 ")) && asked.first().contains(QStringLiteral("59.60 Hz")),
                 qPrintable(asked.first()));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen --features crt_output=2")
                     .arg(setup.games, streetData));
        QTest::ignoreMessage(QtInfoMsg, QRegularExpression(QStringLiteral(
            "^\\[Arcade\\] Game's own mode for tshoot in Spelunkomp: 320x240 .* asked for, from its 320x240 at 60\\.018379 Hz$")));
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(asked.size(), 2);
        QVERIFY2(asked.last().startsWith(QStringLiteral("320x240 ")) && asked.last().contains(QStringLiteral("60.02 Hz")),
                 qPrintable(asked.last()));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tshoot.zip --settings %2/settings.ini --saves %2/saves --fullscreen "
                                "--features scaling=1")
                     .arg(setup.games, shooterData));
        // Not on a PC, whose graphics cards refuse so slow a pixel clock.
        arcade.setBoard(board::Family::Other);
        QTest::ignoreMessage(QtInfoMsg, "[Arcade] Game's own mode for tshoot in Spelunkomp: none, a PC's graphics card "
                                        "makes no picture with so few columns");
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(asked.size(), 2);
        arcade.setBoard(board::Family::Pi5);

        // On Auto, only where the menu or the picture would be squeezed,
        // and never another signal than the menus': the screen's own mode
        // on other columns, its lines and refresh rate as they are, which a
        // monitor that holds the menus holds too. JAMMA's 1920x288 at 50 Hz
        // on 384, square ones, neither told of the arcade monitor; on
        // 1920x240 the vertical game's alone, on 320; 720x240 on 1920 for
        // SF3comp's, told of it, and on 320 for the vertical one; on
        // 640x480 neither's. Off: never, and the vertical game is MAME's
        // again.
        const auto ownMode = [&](const char *value) {
            arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("own_video_mode"), QLatin1String(value));
        };
        const auto modesOf = [&](const QString &set) {
            asked.clear();
            [&] { QVERIFY(play(set)); }();
            return asked.join(QLatin1Char('|'));
        };
        ownMode("Auto");
        const auto onScreen = [&](const char *line) {
            modetest::ModeLine screen;
            std::string why;
            QVERIFY2(modetest::parseModeLine(line, &screen, &why), why.c_str());
            handoff.setModeSetter(kernel, screen);
            arcade.setScreen(true, QSize(screen.hdisplay, screen.vdisplay), screen.refreshHz());
        };
        onScreen("1920x288 39.0 1920 1992 2176 2496 288 291 294 312 -hsync -vsync");
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        const QString square = QStringLiteral("384x288  15.625 kHz  50.08 Hz  7.797 MHz");
        QTest::ignoreMessage(QtInfoMsg, "[Arcade] tstreet3 in SF3comp: the screen's own mode asked for with 384 pixels "
                                        "across, not 1920");
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), square);
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen")
                     .arg(setup.games, streetData));
        QCOMPARE(modesOf(QStringLiteral("tshoot")), square);
        QVERIFY(linesOf(log).value(0).endsWith(QStringLiteral(" --fullscreen --features scaling=1")));
        // A PC's graphics card makes no picture so few across.
        arcade.setBoard(board::Family::Other);
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), QString());
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), QStringLiteral("mame"));
        // Nor is a Pi 4's or a Pi 3's asked on Auto: whether its firmware
        // changes the mode isn't known until On has asked it to.
        for (const board::Family family : { board::Family::Pi4, board::Family::Pi3 }) {
            arcade.setBoard(family);
            QCOMPARE(modesOf(QStringLiteral("tstreet3")), QString());
            QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), QStringLiteral("mame"));
        }
        arcade.setBoard(board::Family::Pi5);
        onScreen("1920x240 39.0 1920 1992 2176 2496 240 243 246 262 -hsync -vsync");
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), QString());
        QVERIFY(linesOf(log).value(0).contains(QStringLiteral("crt_output=2")));
        QCOMPARE(modesOf(QStringLiteral("tshoot")), QStringLiteral("320x240  15.625 kHz  59.64 Hz  6.500 MHz"));
        QVERIFY(!linesOf(log).value(0).contains(QStringLiteral("crt_output")));
        onScreen("720x240 13.5 720 739 801 858 240 243 246 262 -hsync -vsync");
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), QStringLiteral("1920x240  15.734 kHz  60.05 Hz  36.000 MHz"));
        QVERIFY(linesOf(log).value(0).contains(QStringLiteral("crt_output=2")));
        QVERIFY(modesOf(QStringLiteral("tshoot")).startsWith(QStringLiteral("320x240  15.73")));
        // (on a PC too: as many columns as it is given for On)
        arcade.setBoard(board::Family::Other);
        QVERIFY(modesOf(QStringLiteral("tstreet3")).startsWith(QStringLiteral("1920x240 ")));
        QCOMPARE(modesOf(QStringLiteral("tshoot")), QString());
        arcade.setBoard(board::Family::Pi5);
        arcade.setScreen(true, QSize(640, 480), 59.94);
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), QString());
        QCOMPARE(modesOf(QStringLiteral("tshoot")), QString());
        ownMode("Off");
        arcade.setScreen(true, QSize(1920, 288), 50);
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), QStringLiteral("mame"));
        QCOMPARE(modesOf(QStringLiteral("tstreet3")), QString());
        QVERIFY(!linesOf(log).value(0).contains(QStringLiteral("crt_output")));
        // SF3comp's picture fills the screen all the same (its "shape").
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        // The list hears of another shape of the screen, which may be another
        // engine for a game, and only of another.
        {
            QSignalSpy changed(&arcade, &ArcadeBackend::gamesChanged);
            const auto shape = [&](const char *value) {
                arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("screen_shape"), QLatin1String(value));
            };
            shape("Square Pixels");
            QCOMPARE(changed.count(), 1);
            QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
            shape("Square Pixels");
            QCOMPARE(changed.count(), 1);
            shape("Auto");
            QCOMPARE(changed.count(), 2);
            QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), QStringLiteral("mame"));
        }
        arcade.setScreen(false, QSize(), 0);

        // A monitor turned for vertical games (Vertical Games): Spelunkomp's
        // shooter, a 270, as its board sends the picture on one turned left,
        // turned half round on one turned right; SF3comp's game, across, as
        // it is. On a monitor that stays turned (Settings → Screen →
        // Rotation), the games its programs can't turn pass to MAME on Auto,
        // and stay with their engine where it is chosen, stood up on the
        // screen as it is, which the log says.
        const QString shooterArgs = QStringLiteral("args --roms %1/tshoot.zip --settings %2/settings.ini --saves %2/saves "
                                                   "--fullscreen")
                                        .arg(setup.games, shooterData);
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("vertical_monitor"), QStringLiteral("Turned Left"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0), shooterArgs + QStringLiteral(" --features screen=1"));
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("vertical_monitor"), QStringLiteral("Turned Right"));
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0), shooterArgs + QStringLiteral(" --features screen=2"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("vertical_monitor"), QStringLiteral("Horizontal"));
        QVERIFY(core.save_setting(QString(), QStringLiteral("monitor"), QStringLiteral("Turned Left")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), QStringLiteral("mame"));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
        const auto autoLabel = [&](const QString &set) {
            return arcade.engineChoices(set).at(0).toMap().value(QStringLiteral("label")).toString();
        };
        QCOMPARE(autoLabel(QStringLiteral("tstreet3")), QStringLiteral("Auto (MAME)"));
        // In an engine's own list Auto is that engine for the games it
        // plays, whatever Auto is elsewhere, and a choice made for a game
        // still goes before it; any other list, and another engine's games,
        // as ever.
        {
            QSignalSpy opened(&arcade, &ArcadeBackend::openListChanged);
            arcade.setOpenList(sf3);
            QCOMPARE(arcade.openList(), sf3);
            QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
            QCOMPARE(arcade.gameDetails(QStringLiteral("tstreet3")).value(QStringLiteral("engineName")).toString(),
                     QStringLiteral("SF3comp"));
            QCOMPARE(autoLabel(QStringLiteral("tstreet3")), QStringLiteral("Auto (SF3comp)"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
            arcade.setEngine(QStringLiteral("tstreet3"), QStringLiteral("mame"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), QStringLiteral("mame"));
            QCOMPARE(autoLabel(QStringLiteral("tstreet3")), QStringLiteral("Auto (SF3comp)"));
            arcade.setEngine(QStringLiteral("tstreet3"), QStringLiteral("auto"));
            QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
            arcade.setOpenList(QStringLiteral("all"));
            QCOMPARE(arcade.openList(), QString());
            QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), QStringLiteral("mame"));
            arcade.setOpenList(QStringLiteral("players"));
            QCOMPARE(opened.count(), 2);
        }
        arcade.setEngine(QStringLiteral("tstreet3"), sf3);
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral(
            "^\\[Arcade\\] SF3comp can't turn tstreet3 for a monitor Turned Left: its picture stands up on the screen as it is$")));
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen")
                     .arg(setup.games, streetData));
        QVERIFY(core.save_setting(QString(), QStringLiteral("monitor"), QStringLiteral("None")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
    }

    // TAD reComp's programs (TAD reComp Programs, the app's own row with a
    // list of the test's) beside TAD reComp's core in RetroArch, which a
    // package brings: the core plays Blood Bros. until the programs are
    // installed, then the programs do on Auto, each of the two when chosen,
    // and the core again on a monitor turned for good, which the programs
    // can't stand an across game up on. Over the network the core plays it,
    // as the programs have no netcode. A program is started with --roms and
    // its settings and saves in the game's folder; macOS, which the release
    // has no archive for, isn't offered them.
    void tadPrograms() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        const QString tad = QStringLiteral("tadprograms");
        const recomp::Project project = projectOf(tad);
        QCOMPARE(project.name, QStringLiteral("TAD reComp Programs"));
        QCOMPARE(project.pins, QStringLiteral("TADRECOMP"));
        QCOMPARE(project.version, recomp::pin(QStringLiteral("TADRECOMP_VERSION")));
        QCOMPARE(project.romOption, QStringLiteral("--roms"));
        QCOMPARE(project.romFormats, QStringList({ "zip", "folder" }));
        QVERIFY(!project.readsEveryFormat());
        QCOMPARE(project.dataArgs, QStringList({ "--settings", "{data}/settings.ini", "--saves", "{data}/saves" }));
        QVERIFY(!recompnet::playsOnline(project) && !recompnet::playsOnLan(project));
        QCOMPARE(recomp::archiveName(project, QStringLiteral("linux-arm64")), QStringLiteral("TADreComp-linux-arm64.tar.gz"));
        QCOMPARE(recomp::archiveUrl(project, QStringLiteral("windows-x64")).toString(),
                 QStringLiteral("https://github.com/mehmetraif/TAD-Corporation-Games-reComp/releases/download/v%1/"
                                "TADreComp-windows-x64.zip")
                     .arg(project.version));
        QCOMPARE(recomp::unavailableReason(project, QStringLiteral("linux"), QStringLiteral("arm64")), QString());
        // A release for every system OSD/OS runs on, the BSDs too.
        for (const auto &[os, arch] : { std::pair{ "macos", "arm64" }, std::pair{ "windows", "x86_64" },
                                        std::pair{ "freebsd", "x86_64" }, std::pair{ "openbsd", "x86_64" } }) {
            QCOMPARE(recomp::unavailableReason(project, QLatin1String(os), QLatin1String(arch)), QString());
            QVERIFY2(ProgramInstaller::recomp(project, QStringLiteral("/data"),
                                              recomp::systemOf(QLatin1String(os), QLatin1String(arch))).available, os);
        }
        QCOMPARE(recomp::archiveName(project, QStringLiteral("freebsd-amd64")), QStringLiteral("TADreComp-freebsd-amd64.tar.gz"));
        for (const QString &system : { QStringLiteral("linux-arm64"), QStringLiteral("linux-x86_64"), QStringLiteral("windows-x64"),
                                       QStringLiteral("macos"), QStringLiteral("freebsd-amd64"), QStringLiteral("openbsd-amd64") })
            QVERIFY2(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(recomp::sha256Of(project, system)).hasMatch(),
                     qPrintable(system));
        QCOMPARE(recomp::archiveProgram(project, QStringLiteral("macos")),
                 QStringLiteral("TAD reComp.app/Contents/MacOS/tadrecomp"));
        QCOMPARE(recomp::programPath(project, QStringLiteral("/d"), QStringLiteral("openbsd-amd64"), QStringLiteral("toki")),
                 QStringLiteral("/d/toki"));

        Setup setup(true);
        const QJsonObject brawl{
            { "id", "bloodbro" }, { "name", "Blood Bros." }, { "set", "bloodbro" }, { "parent", "bloodbro" },
            { "setName", "Blood Bros. (World?)" }, { "board", "bloodbro" }, { "players", 2 },
            { "buttons", QJsonArray{ "Fire", "Roll", "Dynamite" } },
            { "screen", QJsonObject{ { "width", 256 }, { "height", 224 }, { "refresh", 59.39 } } },
            { "files", QJsonObject{ { "program", romList({ "bb.u021", "bb.u022" }) }, { "graphics", romList({ "bb.u061" }) },
                                    { "sound_program", romList({ "bb.u1016" }) }, { "samples", romList({ "bb.u095" }) },
                                    { "key", QJsonArray{} } } },
            { "others", QJsonArray{} } };
        writeFile(setup.data.path() + QStringLiteral("/modules/arcade/tadrecomp-sets.json"),
                  QJsonDocument(QJsonObject{ { "version", project.version }, { "games", QJsonArray{ brawl } },
                                             { "leftOut", QJsonObject{} } })
                      .toJson());
        writeSetZip(setup.games + QStringLiteral("/bloodbro.zip"), { "bb.u021", "bb.u022", "bb.u061", "bb.u1016", "bb.u095" });
        // A mod of it, which the core alone plays.
        writeSetZip(setup.games + QStringLiteral("/bloodbro-hack.zip"), { "bb.u021", "bb.u022", "bb.u061", "bb.u1016", "bb.u095" });
        // RetroArch and TAD reComp's core, as a package brings them.
        writeFile(setup.data.path() + QStringLiteral("/bin/retroarch"), "#!/bin/sh\nexit 0\n");
        QFile::setPermissions(setup.data.path() + QStringLiteral("/bin/retroarch"),
                              QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        writeFile(QFileInfo(libretro::downloadedCore(setup.data.path())).path() + QStringLiteral("/tadrecomp_libretro.so"));
        const QString system = QStringLiteral("linux-x86_64");
        const QString folder = recomp::installFolder(project, setup.data.path());
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        const auto labels = [](const QVariantList &choices) {
            QStringList list;
            for (const QVariant &c : choices)
                list << c.toMap().value(QStringLiteral("label")).toString()
                            + (c.toMap().value(QStringLiteral("current")).toBool() ? QStringLiteral(" *") : QString());
            return list;
        };

        // The core alone: it plays the game, the programs not installed.
        {
            ArcadeBackend arcade(setup.data.path(), setup.data.path(), nullptr, nullptr);
            readAll(arcade);
            QVERIFY(arcade.tadReady());
            QVERIFY(!arcade.recompInstalled(tad));
            QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), QStringLiteral("tadrecomp"));
        }

        // The programs installed: theirs on Auto, each one chosen, the core
        // over the network.
        writeFile(recomp::launcherPath(project, folder, system), "a stand-in launcher\n");
        const QString program = recomp::programPath(project, folder, system, QStringLiteral("bloodbro"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
        readAll(arcade);
        QVERIFY(arcade.recompInstalled(tad));
        QVERIFY(arcade.recompPlays(tad, QStringLiteral("bloodbro")));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), tad);
        QCOMPARE(arcade.engineName(tad), QStringLiteral("TAD reComp Programs"));
        // No menu: Esc, or Coin and Start held, ends its programs.
        QCOMPARE(arcade.wayBack(tad), QStringLiteral("quit"));
        QVERIFY(projectOf(kCps2).menu);
        QCOMPARE(labels(arcade.engineChoices(QStringLiteral("bloodbro"))),
                 QStringList({ "Auto (TAD reComp Programs) *", "MAME", "TAD reComp", "TAD reComp Programs" }));
        QCOMPARE(arcade.netEngine(QStringLiteral("bloodbro"), true), QStringLiteral("tadrecomp"));
        QCOMPARE(arcade.netEngine(QStringLiteral("bloodbro"), false), QStringLiteral("tadrecomp"));
        // Both lists: the game, and the mod of it, which plays in the core.
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro-hack")), QStringLiteral("tadrecomp"));
        const auto sorted = [](QStringList list) {
            list.sort();
            return list;
        };
        QCOMPARE(sorted(ids(arcade.filterGames(tad, 0, 10), "set")), QStringList({ "bloodbro", "bloodbro-hack" }));
        QCOMPARE(sorted(ids(arcade.filterGames(QStringLiteral("tadrecomp"), 0, 10), "set")),
                 QStringList({ "bloodbro", "bloodbro-hack" }));
        QStringList listIds = ids(arcade.filters());
        QVERIFY(listIds.indexOf(QStringLiteral("tadrecomp")) >= 0);
        QVERIFY(listIds.indexOf(QStringLiteral("tadrecomp")) < listIds.indexOf(tad));
        QCOMPARE(sorted(ids(arcade.requestEntries(tad).toList(), "game")), QStringList({ "bloodbro", "bloodbro-hack" }));
        QVERIFY(ids(arcade.requestEntries(QStringLiteral("top")).toList(), "path").contains(QStringLiteral("tadrecomp")));
        QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
        arcade.machineCapabilities();
        QVERIFY(options.value(0).value(1).toStringList().contains(QStringLiteral("recomp_tadprograms")));
        arcade.setEngine(QStringLiteral("bloodbro"), QStringLiteral("tadrecomp"));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), QStringLiteral("tadrecomp"));
        QCOMPARE(labels(arcade.engineChoices(QStringLiteral("bloodbro"))).value(2), QStringLiteral("TAD reComp *"));
        arcade.setEngine(QStringLiteral("bloodbro"), tad);
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), tad);
        arcade.setEngine(QStringLiteral("bloodbro"), QStringLiteral("mame"));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), QStringLiteral("mame"));
        arcade.setEngine(QStringLiteral("bloodbro"), QStringLiteral("auto"));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), tad);
        // Each in its own list.
        arcade.setOpenList(QStringLiteral("tadrecomp"));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), QStringLiteral("tadrecomp"));
        arcade.setOpenList(tad);
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), tad);
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro-hack")), QStringLiteral("tadrecomp"));
        arcade.setOpenList(QString());

        // Played in its program, its settings and saves in the game's folder.
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY(arcade.play(QStringLiteral("bloodbro")));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        const QString gameData = folder + QStringLiteral("/user/Blood Bros.");
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/bloodbro.zip --settings %2/settings.ini --saves %2/saves --fullscreen")
                     .arg(setup.games, gameData));
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(folder));
        QVERIFY(QFileInfo(gameData + QStringLiteral("/saves")).isDir());

        // A monitor that stays turned: the core on Auto, which turns the
        // picture; the programs where they are chosen.
        QVERIFY(core.save_setting(QString(), QStringLiteral("monitor"), QStringLiteral("Turned Left")));
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), QStringLiteral("tadrecomp"));
        arcade.setEngine(QStringLiteral("bloodbro"), tad);
        QCOMPARE(arcade.engineOf(QStringLiteral("bloodbro")), tad);
        QVERIFY(core.save_setting(QString(), QStringLiteral("monitor"), QStringLiteral("None")));
    }

    // A .7z set in SF3comp, whose programs read zips and folders: it plays
    // there all the same, on Auto and in its filter, from a copy of its files
    // in a folder made the first time it is played (the program given the
    // copy, the loading screen's line saying so meanwhile, the game
    // counted as running, the engine neither downloaded again nor removed
    // under it, a second game refused), and from that copy after; made again
    // as the set changes, and the game ending as never started where it
    // can't be made; taken away once the set is gone, and with the engine.
    // Spelunkomp's programs read a 7z: its own played as it is, with no copy.
    void sevenZipPlay() {
        Setup setup(true);
        // An SF3comp that reads a set's zip or folder only (0.2.0-beta.2
        // did), so a .7z set plays from a copy.
        writeProjects(setup.data.path(), projectsReading(QStringLiteral("sf3comp"), { "zip", "folder" }));
        writeSiblingCatalogs(setup.data.path());
        const QString set = setup.games + QStringLiteral("/tstreet3.7z");
        writeSet7z(set, streetFiles());
        writeSet7z(setup.games + QStringLiteral("/tshoot.7z"), shooterFiles());
        const QString sf3 = QStringLiteral("sf3comp");
        const QString cave = QStringLiteral("spelunkomp");
        const QString system = QStringLiteral("linux-x86_64");
        for (const auto &[id, game] : { std::pair{ sf3, QStringLiteral("street") }, std::pair{ cave, QStringLiteral("shooter") } }) {
            const recomp::Project project = projectOf(id);
            const QString folder = recomp::installFolder(project, setup.data.path());
            writeFile(recomp::launcherPath(project, folder, system), "a stand-in launcher\n");
            const QString program = recomp::programPath(project, folder, system, game);
            writeFile(program, kFakeProgram);
            QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        const QString sf3Folder = recomp::installFolder(projectOf(sf3), setup.data.path());
        const QString copies = sf3Folder + QStringLiteral("/sets");
        const QString copy = copies + QStringLiteral("/tstreet3");
        const QString streetData = sf3Folder + QStringLiteral("/user/Test Street III");
        const QString shooterData = recomp::installFolder(projectOf(cave), setup.data.path()) + QStringLiteral("/user/Test Shooter");
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        readAll(arcade);
        QVERIFY(arcade.recompPlays(sf3, QStringLiteral("tstreet3")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
        QCOMPARE(ids(arcade.filterGames(sf3, 0, 10), "set"), QStringList({ "tstreet3" }));
        QCOMPARE(arcade.engineOf(QStringLiteral("tshoot")), cave);
        // The check kept with the kinds it was made for, the set's copy said.
        QJsonObject checked = QJsonDocument::fromJson(contents(setup.data.path() + QStringLiteral("/arcade/recomp-sf3comp-check.json"))).object();
        QCOMPARE(checked.value(QStringLiteral("reads")).toString(), QStringLiteral("zip,folder"));
        QVERIFY(checked.value(QStringLiteral("sets")).toObject().value(QStringLiteral("tstreet3")).toObject().value(QStringLiteral("copy")).toBool());
        checked = QJsonDocument::fromJson(contents(setup.data.path() + QStringLiteral("/arcade/recomp-spelunkomp-check.json"))).object();
        QVERIFY(!checked.contains(QStringLiteral("reads")));
        QVERIFY(!QFileInfo::exists(copy));

        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QSignalSpy preparing(&arcade, &ArcadeBackend::preparingChanged);
        QSignalSpy running(&arcade, &ArcadeBackend::runningChanged);
        const auto play = [&](const QString &name) {
            QFile::remove(log);
            finished.clear();
            if (!arcade.play(name))
                return false;
            [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
            return finished.first().at(1).toString() == QLatin1String("ok");
        };
        const QString args = QStringLiteral("args --rom %1 --eeprom %2/saves/eeprom.bin --settings %2/settings.ini --fullscreen")
                                 .arg(copy, streetData);

        // The first time: the copy made first, the loading screen saying so,
        // the game running meanwhile and the engine kept as it is.
        QVERIFY(arcade.play(QStringLiteral("tstreet3")));
        QVERIFY(arcade.running());
        QCOMPARE(running.size(), 1);
        QCOMPARE(arcade.preparing(), QStringLiteral("Unpacking the set for SF3comp, the first time only"));
        QCOMPARE(preparing.size(), 1);
        arcade.removeRecomp(sf3);
        arcade.downloadRecomp(sf3);
        QVERIFY(!removing(arcade, sf3) && !downloading(arcade, sf3));
        QVERIFY(!arcade.play(QStringLiteral("tshoot")));
        QCOMPARE(arcade.lastError(), QStringLiteral("A game is still running"));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(arcade.preparing(), QString());
        QCOMPARE(preparing.size(), 2);
        QCOMPARE(linesOf(log).value(0), args);
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(sf3Folder));
        QStringList expected = streetFiles();
        expected.sort();
        QCOMPARE(QDir(copy).entryList(QDir::Files, QDir::Name), expected);
        QVERIFY(QFileInfo(streetData + QStringLiteral("/saves")).isDir());
        // After: from the copy, nothing unpacked.
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(preparing.size(), 2);
        QCOMPARE(linesOf(log).value(0), args);

        // Spelunkomp's: its 7z as it is.
        QVERIFY(play(QStringLiteral("tshoot")));
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --roms %1/tshoot.7z --settings %2/settings.ini --saves %2/saves --fullscreen")
                     .arg(setup.games, shooterData));
        QVERIFY(QFileInfo(shooterData + QStringLiteral("/saves")).isDir());
        QVERIFY(!QFileInfo::exists(recomp::installFolder(projectOf(cave), setup.data.path()) + QStringLiteral("/sets")));
        QCOMPARE(preparing.size(), 2);

        // The set changed since its copy: made again as it starts.
        QList<std::pair<QString, QByteArray>> again;
        for (const QString &name : streetFiles())
            again.prepend({ name, romData(name) });
        writeFile(set, sevenZip(again));
        QVERIFY(play(QStringLiteral("tstreet3")));
        QCOMPARE(preparing.size(), 4);
        QCOMPARE(linesOf(log).value(0), args);
        // One that can't be made (a file of it another dump since it was
        // checked): never started, saying why, nothing of it left.
        writeSet7z(set, streetFiles(), QStringLiteral("ts3-simm3.0"));
        QTest::ignoreMessage(QtWarningMsg, "[Arcade] SF3comp could not unpack the set: Missing file: ts3-simm3.0");
        QVERIFY(!play(QStringLiteral("tstreet3")));
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("failed_to_start"));
        QCOMPARE(finished.first().at(2).toString(), QStringLiteral("SF3comp could not unpack the set: Missing file: ts3-simm3.0"));
        QVERIFY(!QFileInfo::exists(log));
        QVERIFY(!arcade.running());
        QVERIFY(!QFileInfo::exists(copies + QStringLiteral("/.tstreet3.part")));

        // The set gone: its copy taken away at the next check.
        QFile::remove(set);
        readAll(arcade);
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompVerdict(sf3, QStringLiteral("tstreet3")) && !arcade.recompChecking(sf3), 10000);
        QCOMPARE(QDir(copies).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList());
        // Back, played: its copy made; the engine removed: gone with it.
        writeSet7z(set, streetFiles());
        readAll(arcade);
        QTRY_VERIFY_WITH_TIMEOUT(arcade.recompPlays(sf3, QStringLiteral("tstreet3")) && !arcade.recompChecking(sf3), 10000);
        QVERIFY(play(QStringLiteral("tstreet3")));
        QVERIFY(QFileInfo(copy).isDir());
        arcade.removeRecomp(sf3);
        QTRY_VERIFY_WITH_TIMEOUT(!removing(arcade, sf3), 10000);
        QVERIFY(!QFileInfo::exists(sf3Folder));
    }

    // A download older than the version this OSD/OS pins (its SOURCE.txt's
    // tag), whose programs may read no .7z (SF3comp before 0.3.0, CPS-2
    // Recomp before 2.2.0), until its page's Update: a .7z set plays from a
    // copy all the same, the check kept with the kinds it read. Updated, the
    // set plays as it is, checked again for what the programs read now.
    void sevenZipOlderDownload() {
        Setup setup(true);
        writeSiblingCatalogs(setup.data.path());
        const QString sf3 = QStringLiteral("sf3comp");
        const recomp::Project project = projectOf(sf3);
        QVERIFY(project.readsEveryFormat());
        const QString set = setup.games + QStringLiteral("/tstreet3.7z");
        writeSet7z(set, streetFiles());
        const QString system = QStringLiteral("linux-x86_64");
        const QString folder = recomp::installFolder(project, setup.data.path());
        writeFile(recomp::launcherPath(project, folder, system), "a stand-in launcher\n");
        const QString program = recomp::programPath(project, folder, system, QStringLiteral("street"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString source = folder + QStringLiteral("/SOURCE.txt");
        writeFile(source, "Source for this version (GPL-3.0): https://example.invalid/sf3comp/tree/v0.2.0-beta.2\n");
        const QString copy = folder + QStringLiteral("/sets/tstreet3");
        const QString data = folder + QStringLiteral("/user/Test Street III");
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        readAll(arcade);
        QVERIFY(arcade.recompPlays(sf3, QStringLiteral("tstreet3")));
        const QString checkFile = setup.data.path() + QStringLiteral("/arcade/recomp-sf3comp-check.json");
        QJsonObject checked = QJsonDocument::fromJson(contents(checkFile)).object();
        QCOMPARE(checked.value(QStringLiteral("reads")).toString(), QStringLiteral("zip,folder"));
        QVERIFY(arcade.recompVerdict(sf3, QStringLiteral("tstreet3"))->copy);

        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        const auto play = [&] {
            QFile::remove(log);
            finished.clear();
            if (!arcade.play(QStringLiteral("tstreet3")))
                return false;
            [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
            return finished.first().at(1).toString() == QLatin1String("ok");
        };
        const QString args = QStringLiteral("args --rom %1 --eeprom %2/saves/eeprom.bin --settings %2/settings.ini --fullscreen");
        QVERIFY(play());
        QCOMPARE(linesOf(log).value(0), args.arg(copy, data));
        QVERIFY(QFileInfo(copy).isDir());

        // Updated to the version pinned: the .7z as it is, its copy gone.
        writeFile(source, "Source for this version (GPL-3.0): https://example.invalid/sf3comp/tree/v" + project.version.toUtf8()
                              + "\n");
        readAll(arcade);
        QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompVerdict(sf3, QStringLiteral("tstreet3"))->copy, 10000);
        checked = QJsonDocument::fromJson(contents(checkFile)).object();
        QVERIFY(!checked.contains(QStringLiteral("reads")));
        QVERIFY(!QFileInfo::exists(copy));
        QVERIFY(play());
        QCOMPARE(linesOf(log).value(0), args.arg(set, data));
    }

    // The way back from it: Coin and Start held on a pad (a stand-in node of
    // input_event's) for the hold's time ask its program to close, once,
    // which it does as from its menu's Quit, and the game ends played out;
    // a tap of the two, or either alone, does nothing from here.
    void holdToLeave() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        const QString program = recomp::programPath(cps2(), setup.folder, QStringLiteral("linux-x86_64"), QStringLiteral("fighter"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "wait");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        readAll(arcade);
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QSignalSpy held(arcade.padHold(), &PadHold::held);
        arcade.padHold()->setHoldMs(400);
        QVERIFY(arcade.play(QStringLiteral("tfightu")));
        QVERIFY(arcade.padHold()->watching());
        int pipe[2];
        QVERIFY(::pipe(pipe) == 0);
        const auto closePipe = qScopeGuard([&pipe] {
            ::close(pipe[0]);
            ::close(pipe[1]);
        });
        arcade.padHold()->adoptForTest(pipe[0], BTN_SELECT, BTN_START);
        QTRY_VERIFY(linesOf(log).size() >= 5);

        // A tap: the game's menu, nothing from here.
        key(pipe[1], BTN_SELECT, 1);
        key(pipe[1], BTN_START, 1);
        QTest::qWait(150);
        key(pipe[1], BTN_START, 0);
        key(pipe[1], BTN_SELECT, 0);
        // Start alone, held long.
        key(pipe[1], BTN_START, 1);
        QTest::qWait(700);
        key(pipe[1], BTN_START, 0);
        QCOMPARE(held.size(), 0);
        QVERIFY(arcade.running());
        QVERIFY(!linesOf(log).contains(QStringLiteral("quit")));

        // Held: the program asked to close, once; the game played out.
        key(pipe[1], BTN_SELECT, 1);
        key(pipe[1], BTN_START, 1);
        QTRY_COMPARE_WITH_TIMEOUT(held.size(), 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(finished.first().at(2).toString(), QString());
        QVERIFY(linesOf(log).contains(QStringLiteral("quit")));
        QCOMPARE(held.size(), 1);
        QVERIFY(!arcade.padHold()->watching());
        QVERIFY(arcade.gameDetails(QStringLiteral("tfightu")).value(QStringLiteral("playTime")).toLongLong() >= 1);
    }

    // A pad that goes during the game (asleep, out of reach) and comes back
    // is read again, its hold ending the game; one without a Back ends it
    // with its Start alone; and what the kernel's queue left out as it ran
    // over leaves nothing held.
    void padComesBack() {
        QTemporaryDir nodes;
        const QString node = nodes.path() + QStringLiteral("/event7");
        const auto plug = [&node] {
            return ::mkfifo(QFile::encodeName(node).constData(), 0600) == 0;
        };
        const auto writer = [&node] {
            return ::open(QFile::encodeName(node).constData(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        };
        PadHold hold;
        QSignalSpy held(&hold, &PadHold::held);
        hold.setFolderForTest(nodes.path(), BTN_SELECT, BTN_START);
        hold.setHoldMs(300);
        QVERIFY(plug());
        hold.start({});
        QCOMPARE(hold.padCount(), 1);
        int pad = writer();
        QVERIFY(pad >= 0);
        // Gone in the middle of a hold: nothing held, and no longer read.
        key(pad, BTN_SELECT, 1);
        key(pad, BTN_START, 1);
        QTest::qWait(50);
        QVERIFY(QFile::remove(node));
        ::close(pad);
        QTRY_COMPARE(hold.padCount(), 0);
        QTest::qWait(400);
        QCOMPARE(held.size(), 0);
        // Back: read again, by itself.
        QVERIFY(plug());
        QTRY_COMPARE_WITH_TIMEOUT(hold.padCount(), 1, 5000);
        pad = writer();
        QVERIFY(pad >= 0);
        // The queue ran over with the two down: what was held is asked anew
        // (nothing, on a stand-in), so nothing is taken for held.
        key(pad, BTN_SELECT, 1);
        key(pad, BTN_START, 1);
        struct input_event ev = {};
        ev.type = EV_SYN;
        ev.code = SYN_DROPPED;
        QCOMPARE(::write(pad, &ev, sizeof ev), ssize_t(sizeof ev));
        ev.code = SYN_REPORT;
        QCOMPARE(::write(pad, &ev, sizeof ev), ssize_t(sizeof ev));
        QTest::qWait(450);
        QCOMPARE(held.size(), 0);
        key(pad, BTN_SELECT, 1);
        key(pad, BTN_START, 1);
        QTRY_COMPARE(held.size(), 1);
        ::close(pad);

        // No Back: Start alone; not beside an emulator's game, which the
        // two end.
        hold.setFolderForTest(nodes.path(), -1, BTN_START);
        hold.start({}, true);
        QCOMPARE(hold.padCount(), 0);
        hold.start({});
        QCOMPARE(hold.padCount(), 1);
        pad = writer();
        QVERIFY(pad >= 0);
        key(pad, BTN_START, 1);
        QTRY_COMPARE(held.size(), 2);
        ::close(pad);
        hold.stop();
        QCOMPARE(hold.padCount(), 0);
        QVERIFY(!hold.watching());
    }

    // The projects' play together as their rows have it, and what their
    // programs are given for each way of it; a lobby's answer read as
    // anyone could have written it; a host's match under way or not from
    // its program's output; the local network's query and announcement,
    // there and back, and neither taken for RetroArch's or the claims'.
    void netplayWords() {
        const recomp::Project cps2 = projectOf(kCps2);
        const recomp::Project sf3 = projectOf(QStringLiteral("sf3comp"));
        const recomp::Project cave = projectOf(QStringLiteral("spelunkomp"));
        QCOMPARE(cps2.tag, QStringLiteral("CPS2R"));
        QCOMPARE(sf3.tag, QStringLiteral("SF3C"));
        QCOMPARE(cave.tag, QStringLiteral("SPLK"));
        // The protocol each release pinned speaks, its lobby's, as their
        // services count them: CPS-2 Recomp's own number, SF3comp's 3000
        // more than its own and Spelunkomp's 4000 more. Each rises with its
        // release (.github/workflows/engines.yml), so only the range is
        // held here.
        QVERIFY2(cps2.onlineProtocol > 0 && cps2.onlineProtocol < 1000, qPrintable(QString::number(cps2.onlineProtocol)));
        QVERIFY2(sf3.onlineProtocol > 3000 && sf3.onlineProtocol < 4000, qPrintable(QString::number(sf3.onlineProtocol)));
        QVERIFY2(cave.onlineProtocol > 4000 && cave.onlineProtocol < 5000, qPrintable(QString::number(cave.onlineProtocol)));
        for (const recomp::Project &p : { cps2, sf3, cave }) {
            QVERIFY2(recompnet::playsOnline(p), qPrintable(p.id));
            QVERIFY2(recompnet::playsOnLan(p), qPrintable(p.id));
            QVERIFY2(p.onlineUnlisted, qPrintable(p.id));
            QCOMPARE(p.lanPort, 7845);
        }
        // Viewers: CPS-2 Recomp's alone, online and on the local network.
        QVERIFY(recompnet::canWatch(cps2, false) && recompnet::canWatch(cps2, true));
        QVERIFY(!recompnet::canWatch(sf3, false) && !recompnet::canWatch(sf3, true));
        QVERIFY(!recompnet::canWatch(cave, false) && !recompnet::canWatch(cave, true));
        QCOMPARE(recompnet::lobbyUrl(cps2.online, 28).toString(),
                 QStringLiteral("https://cps2recomp-online.tmcleroy.workers.dev/v1/lobby?protocol=28"));
        QCOMPARE(recompnet::lobbyUrl(QStringLiteral("http://127.0.0.1:8/stand-in/"), 3007).toString(),
                 QStringLiteral("http://127.0.0.1:8/stand-in/v1/lobby?protocol=3007"));
        for (const auto &[service, protocol] :
             { std::pair{ "", 22 }, std::pair{ "ftp://example.invalid", 22 }, std::pair{ "https://example.invalid", 0 },
               std::pair{ "not a service", 22 } })
            QVERIFY2(recompnet::lobbyUrl(QLatin1String(service), protocol).isEmpty(), service);

        // What each way gives a program, after its set and its own options.
        using recompnet::Way;
        const auto args = [](const recomp::Project &p, Way way, const QString &name = QString(), int gamePlayers = 2,
                             int controllers = 1) {
            recompnet::Play play;
            play.way = way;
            play.code = QStringLiteral("K7QM2X");
            play.address = QStringLiteral("192.168.1.20");
            play.name = name;
            play.gamePlayers = gamePlayers;
            play.controllers = controllers;
            return recompnet::arguments(p, play).join(QLatin1Char(' '));
        };
        const QString ann = QStringLiteral("Ann");
        QCOMPARE(args(cps2, Way::Host, ann), QStringLiteral("--host --net-list --net-name Ann --net-spectators"));
        QCOMPARE(args(cps2, Way::Host), QStringLiteral("--host --net-list --net-spectators"));
        QCOMPARE(args(cps2, Way::Unlisted, ann), QStringLiteral("--host --net-name Ann --net-spectators"));
        QCOMPARE(args(cps2, Way::Join, ann), QStringLiteral("--join K7QM2X --net-name Ann"));
        QCOMPARE(args(cps2, Way::Watch), QStringLiteral("--watch K7QM2X"));
        QCOMPARE(args(cps2, Way::LanHost, ann),
                 QStringLiteral("--host 7845 --net-service off --net-name Ann --net-spectators"));
        QCOMPARE(args(cps2, Way::LanJoin), QStringLiteral("--join 192.168.1.20:7845 --net-service off"));
        QCOMPARE(args(cps2, Way::LanWatch, ann),
                 QStringLiteral("--watch 192.168.1.20:7845 --net-service off --net-name Ann"));
        // A game of four: the people at this machine, its controllers, one
        // or two; none said watching, nor in a game of two.
        QCOMPARE(args(cps2, Way::Join, QString(), 4, 2), QStringLiteral("--join K7QM2X --net-people 2"));
        QCOMPARE(args(cps2, Way::LanHost, QString(), 4, 3),
                 QStringLiteral("--host 7845 --net-service off --net-spectators --net-people 2"));
        QCOMPARE(args(cps2, Way::LanJoin, QString(), 4, 1),
                 QStringLiteral("--join 192.168.1.20:7845 --net-service off --net-people 1"));
        QCOMPARE(args(cps2, Way::Watch, QString(), 4, 2), QStringLiteral("--watch K7QM2X"));
        QCOMPARE(args(cps2, Way::Join, QString(), 2, 2), QStringLiteral("--join K7QM2X"));
        QCOMPARE(recompnet::peopleFor(2, 2), 0);
        QCOMPARE(recompnet::peopleFor(4, 0), 1);
        QCOMPARE(recompnet::peopleFor(4, 6), 2);
        // SF3comp's and Spelunkomp's: no viewers, nothing to watch with.
        QCOMPARE(args(sf3, Way::Host, ann), QStringLiteral("--host --net-list --net-name Ann"));
        QCOMPARE(args(sf3, Way::Watch), QString());
        QCOMPARE(args(sf3, Way::LanWatch), QString());
        QCOMPARE(args(cave, Way::Unlisted), QStringLiteral("--host"));
        QCOMPARE(args(cave, Way::LanHost), QStringLiteral("--host 7845 --net-service off"));
        QCOMPARE(args(cave, Way::LanJoin, QStringLiteral("Bo")),
                 QStringLiteral("--join 192.168.1.20:7845 --net-service off --net-name Bo"));
        // The frames a player's buttons are held back, where one is given:
        // CPS-2 Recomp's a default its menu's choice comes before, SF3comp's
        // the host's for both; none watching, none from Spelunkomp, none out
        // of the programs' 0 to 8.
        const auto delayed = [](const recomp::Project &p, Way way, int delay) {
            recompnet::Play play;
            play.way = way;
            play.code = QStringLiteral("K7QM2X");
            play.address = QStringLiteral("192.168.1.20");
            play.delay = delay;
            return recompnet::arguments(p, play).join(QLatin1Char(' '));
        };
        QCOMPARE(delayed(cps2, Way::Join, 2), QStringLiteral("--join K7QM2X --launcher-net-delay 2"));
        QCOMPARE(delayed(cps2, Way::LanHost, 0),
                 QStringLiteral("--host 7845 --net-service off --net-spectators --launcher-net-delay 0"));
        QCOMPARE(delayed(cps2, Way::Watch, 2), QStringLiteral("--watch K7QM2X"));
        QCOMPARE(delayed(cps2, Way::LanWatch, 1), QStringLiteral("--watch 192.168.1.20:7845 --net-service off"));
        QCOMPARE(delayed(sf3, Way::Host, 3), QStringLiteral("--host --net-list --net-delay 3"));
        QCOMPARE(delayed(sf3, Way::LanJoin, 1), QStringLiteral("--join 192.168.1.20:7845 --net-service off --net-delay 1"));
        QCOMPARE(delayed(cave, Way::LanHost, 2), QStringLiteral("--host 7845 --net-service off"));
        QCOMPARE(delayed(cps2, Way::Join, 9), QStringLiteral("--join K7QM2X"));
        QCOMPARE(delayed(cps2, Way::Join, -1), QStringLiteral("--join K7QM2X"));
        // A project with no host out of its lobby: none.
        recomp::Project listedOnly = cps2;
        listedOnly.onlineUnlisted = false;
        QCOMPARE(args(listedOnly, Way::Unlisted), QString());
        QCOMPARE(args(listedOnly, Way::Host), QStringLiteral("--host --net-list --net-spectators"));

        // A lobby's answer: the matches with a game's id and a code that is
        // one, a code once, as the programs take it, its texts printable.
        QString error;
        QVERIFY(recompnet::readLobby("<html>", &error).isEmpty());
        QCOMPARE(error, QStringLiteral("its answer isn't a lobby's"));
        QVERIFY(recompnet::readLobby(QJsonDocument(QJsonObject{ { "rooms", QJsonArray{} } }).toJson(), &error).isEmpty());
        QVERIFY(!error.isEmpty());
        const QJsonArray said{
            QJsonObject{ { "game", "sfa2" }, { "title", "Street Fighter Alpha 2" }, { "version", "2.1.0" },
                         { "code", "k7q-m2x" }, { "name", QStringLiteral("Ann\a \n  Lee") }, { "waiting", 75 },
                         { "watching", false } },
            QJsonObject{ { "game", "ssf2t" }, { "version", "2.1.0" }, { "code", "H4JR9T" }, { "name", "Bo" },
                         { "watching", true }, { "waiting", -5 } },
            QJsonObject{ { "game", "../x" }, { "code", "MNPQRS" } },
            QJsonObject{ { "game", "sfa2" }, { "code", "K7QM20" } },
            QJsonObject{ { "game", "sfa2" }, { "code", "K7QM2X" }, { "name", "again" } },
            QJsonObject{ { "game", "xmvsf" }, { "code", "ABCDEF" }, { "title", QString(100, QLatin1Char('x')) } } };
        const QByteArray lobby = QJsonDocument(QJsonObject{ { "matches", said } }).toJson();
        const QList<recompnet::Match> matches = recompnet::readLobby(lobby, &error);
        QCOMPARE(error, QString());
        QCOMPARE(matches.size(), 3);
        QCOMPARE(matches.at(0).game, QStringLiteral("sfa2"));
        QCOMPARE(matches.at(0).code, QStringLiteral("K7QM2X"));
        QCOMPARE(matches.at(0).title, QStringLiteral("Street Fighter Alpha 2"));
        QCOMPARE(matches.at(0).version, QStringLiteral("2.1.0"));
        QCOMPARE(matches.at(0).name, QStringLiteral("Ann Lee"));
        QCOMPARE(matches.at(0).waiting, 75);
        QVERIFY(!matches.at(0).watching);
        QCOMPARE(matches.at(1).title, QStringLiteral("ssf2t"));
        QCOMPARE(matches.at(1).waiting, 0);
        QVERIFY(matches.at(1).watching);
        QCOMPARE(matches.at(2).game, QStringLiteral("xmvsf"));
        QCOMPARE(matches.at(2).title.size(), recompnet::kMostText);
        QVERIFY(recompnet::isCode(QStringLiteral("K7QM2X")));
        QVERIFY(!recompnet::isCode(QStringLiteral("K7QM2I")));
        QVERIFY(!recompnet::isCode(QStringLiteral("K7QM2")));
        QCOMPARE(recompnet::spacedCode(QStringLiteral("K7QM2X")), QStringLiteral("K7Q-M2X"));

        // A code as it is typed: in capitals, its dash and spaces left out,
        // nothing else let through; where a service is asked for it.
        QCOMPARE(recompnet::typedCode(QStringLiteral(" k7q-m2x ")), QStringLiteral("K7QM2X"));
        QCOMPARE(recompnet::typedCode(QStringLiteral("K7Q M2X")), QStringLiteral("K7QM2X"));
        for (const char *typed : { "K7Q-M20", "K7Q-M2XA", "K7Q-M2", "K7Q_M2X", "" })
            QVERIFY2(recompnet::typedCode(QLatin1String(typed)).isEmpty(), typed);
        QCOMPARE(recompnet::codeUrl(cps2.online, QStringLiteral("K7QM2X")).toString(),
                 QStringLiteral("https://cps2recomp-online.tmcleroy.workers.dev/v1/code/K7QM2X"));
        QCOMPARE(recompnet::codeUrl(QStringLiteral("http://127.0.0.1:8/stand-in/?x=1"), QStringLiteral("K7QM2X")).toString(),
                 QStringLiteral("http://127.0.0.1:8/stand-in/v1/code/K7QM2X"));
        for (const char *service : { "", "ftp://example.invalid", "not a service" })
            QVERIFY2(recompnet::codeUrl(QLatin1String(service), QStringLiteral("K7QM2X")).isEmpty(), service);
        QVERIFY(recompnet::codeUrl(cps2.online, QStringLiteral("../x")).isEmpty());
        QVERIFY(recompnet::codeUrl(cps2.online, QStringLiteral("k7qm2x")).isEmpty());
        // A service's answer for a code, read as anyone could have written
        // it; its refusal's words, printable.
        QVERIFY(!recompnet::readCodeAnswer("<html>", &error));
        QCOMPARE(error, QStringLiteral("its answer isn't a match's"));
        QVERIFY(!recompnet::readCodeAnswer(R"({"game":"../x","version":"2.1.0"})", &error));
        QCOMPARE(error, QStringLiteral("its answer names no game"));
        const std::optional<recompnet::CodeMatch> answer = recompnet::readCodeAnswer(
            QJsonDocument(QJsonObject{ { "game", "sfa2" }, { "title", QStringLiteral("Street Fighter\n  Alpha 2") },
                                       { "version", "v2.1.0" }, { "protocol", 22 }, { "players", 40 } })
                .toJson(),
            &error);
        QVERIFY(answer);
        QCOMPARE(error, QString());
        QCOMPARE(answer->game, QStringLiteral("sfa2"));
        QCOMPARE(answer->title, QStringLiteral("Street Fighter Alpha 2"));
        QCOMPARE(answer->version, QStringLiteral("v2.1.0"));
        QCOMPARE(answer->protocol, 22);
        QCOMPARE(answer->players, 8);
        const std::optional<recompnet::CodeMatch> bare = recompnet::readCodeAnswer(R"({"game":"ssf2t"})");
        QVERIFY(bare);
        QCOMPARE(bare->title, QStringLiteral("ssf2t"));
        QCOMPARE(bare->protocol, 0);
        QCOMPARE(recompnet::serviceError(R"({"error":"That match is full.\u0007"})"), QStringLiteral("That match is full."));
        QCOMPARE(recompnet::serviceError("<html>"), QString());
        // The projects whose services have the route: all three's.
        for (const recomp::Project &p : { cps2, sf3, cave }) {
            QVERIFY2(p.onlineCodeLookup, qPrintable(p.id));
            QVERIFY2(recompnet::joinsByCode(p), qPrintable(p.id));
        }
        recomp::Project noRoute = cps2;
        noRoute.onlineCodeLookup = false;
        QVERIFY(!recompnet::joinsByCode(noRoute));
        recomp::Project offline = cps2;
        offline.online.clear();
        QVERIFY(!recompnet::joinsByCode(offline));

        // A host's match, from its program's last word of it.
        QCOMPARE(recompnet::matchUnderWay(QStringLiteral("ALSA lib pcm.c: Unknown PCM\n")), std::nullopt);
        QCOMPARE(recompnet::matchUnderWay(QStringLiteral("online: Waiting for a player on UDP 7845\n")),
                 std::optional<bool>(false));
        QCOMPARE(recompnet::matchUnderWay(QStringLiteral("online: Waiting for a player\nonline: the match is on\n")),
                 std::optional<bool>(true));
        QCOMPARE(recompnet::matchUnderWay(QStringLiteral("online: the match is on\nonline: Waiting for a player\n")),
                 std::optional<bool>(false));

        // The local network's query, OSD/OS's own, and the answer, there and
        // back, a name's line breaks no keys of their own.
        QVERIFY(recompnet::isLanQuery(recompnet::lanQuery()));
        QVERIFY(recompnet::lanQuery() != libretro::lanQuery());
        QVERIFY(!recompnet::isLanQuery(libretro::lanQuery()));
        QVERIFY(!recompnet::isLanQuery(libretro::claimQuery(2)));
        QVERIFY(!libretro::readClaimQuery(recompnet::lanQuery()));
        QVERIFY(!libretro::isClaimRelease(recompnet::lanQuery()));
        recompnet::Announcement game;
        game.engine = kCps2;
        game.game = QStringLiteral("sfa2");
        game.set = QStringLiteral("sfa2u");
        game.version = QStringLiteral("2.1.0");
        game.name = QStringLiteral("Ann's\nCabinet\nport=1");
        game.port = 7845;
        game.players = 4;
        game.spectators = true;
        const QByteArray packet = recompnet::announcement(game);
        QVERIFY(packet.startsWith("OSDOS RECOMP 1\n"));
        QVERIFY(packet.size() <= recompnet::kMostAnnouncement);
        QVERIFY(!libretro::readLanAnswer(packet, QStringLiteral("192.168.1.20")));
        const std::optional<recompnet::Announcement> back = recompnet::readAnnouncement(packet);
        QVERIFY(back);
        QCOMPARE(back->engine, kCps2);
        QCOMPARE(back->game, QStringLiteral("sfa2"));
        QCOMPARE(back->set, QStringLiteral("sfa2u"));
        QCOMPARE(back->version, QStringLiteral("2.1.0"));
        QCOMPARE(back->name, QStringLiteral("Ann's Cabinet port=1"));
        QCOMPARE(back->port, 7845);
        QCOMPARE(back->players, 4);
        QVERIFY(back->spectators);
        QVERIFY(!back->playing);
        game.playing = true;
        QVERIFY(recompnet::readAnnouncement(recompnet::announcement(game))->playing);
        // Not one: RetroArch's query, OSD/OS's, one without its game, at a
        // port that isn't one, with an engine's id that isn't one, too big.
        const QByteArray head = "OSDOS RECOMP 1\n";
        for (const QByteArray &bad :
             { libretro::lanQuery(), recompnet::lanQuery(),
               head + "engine=cps2recomp\nset=sfa2u\nversion=2.1.0\nport=7845\n",
               head + "engine=cps2recomp\ngame=sfa2\nset=sfa2u\nversion=2.1.0\nport=70000\n",
               head + "engine=../x\ngame=sfa2\nset=sfa2u\nversion=2.1.0\nport=7845\n",
               head + "engine=cps2recomp\ngame=sfa2\nset=sfa2u\nversion=2.1.0\nport=7845\nname="
                   + QByteArray(recompnet::kMostAnnouncement, 'x') })
            QVERIFY2(!recompnet::readAnnouncement(bad), bad.left(60).constData());
    }

    // Online Play with CPS-2 Recomp installed, against stand-ins for its
    // service and for RetroArch's lobby: nothing asked of either while it is
    // off; on, both read in the same refresh, CPS-2 Recomp's lobby for its
    // release's protocol alone, with nothing of the player, no cookie and no
    // account sent, and nothing asked for the engines not installed; its
    // matches of the folder's games that pass its check, at the version
    // installed, listed after RetroArch's rooms in Online Games, each marked
    // with its engine, one under way to be watched; RetroArch Lobby
    // RetroArch's alone. A match joined and one watched, and a game hosted,
    // in its program, by its code, with Online Name, listed and with viewers
    // let in as the project's launcher does, for a game of four with the
    // people at this machine; Host Password hosting it out of the lobby, the
    // password itself given to nothing; a lobby that can't be read said so;
    // turned off, the matches forgotten. A project with no host out of its
    // lobby: a password refused, saying so.
    void onlineGames() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        const QString data = setup.data.path();
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tbrawl.zip"), brawlerFiles());
        for (const char *game : { "fighter", "brawler" }) {
            const QString program = recomp::programPath(cps2(), setup.folder, QStringLiteral("linux-x86_64"), QLatin1String(game));
            writeFile(program, kFakeProgram);
            QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        // FinalBurn Neo in RetroArch (tests/data/arcade's stand-in), for
        // RetroArch's rooms beside them.
        writeFile(setup.games + QStringLiteral("/sf2.zip"));
        writeFile(data + QStringLiteral("/bin/retroarch"), contents(QStringLiteral(TESTS_DIR "/data/arcade/retroarch")));
        QFile::setPermissions(data + QStringLiteral("/bin/retroarch"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        writeFile(libretro::downloadedCore(data));
        writeFile(libretro::downloadedDat(data), contents(QStringLiteral(TESTS_DIR "/data/arcade/fbneo-arcade.dat")));
        const QString coreInfo = data + QStringLiteral("/bin/coreinfo");
        writeFile(coreInfo, "#!/bin/sh\n"
                            "case \"$2\" in *fbneo_libretro*) printf 'name=FinalBurn Neo\\nversion=v1.0.0.03 6e7c2a1\\n' ;;"
                            " *) exit 1 ;; esac\n");
        QFile::setPermissions(coreInfo, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        // RetroArch's lobby, and CPS-2 Recomp's, newest first: Bo's match
        // of the brawler under way, Ann's of the fighter waiting; one of
        // another version, one of a game the folder hasn't, one whose code
        // isn't one, none of them listed.
        m_served.insert("/list", contents(QStringLiteral(TESTS_DIR "/data/arcade/lobby.json")));
        const QByteArray matches = QByteArray(R"({"matches":[
            {"game":"brawler","title":"Test Brawler","version":"v2.1.0","code":"h4j-r9t","name":"Bo","waiting":30,
             "watching":true},
            {"game":"fighter","title":"Test Fighter","version":"2.1.0","code":"K7QM2X","name":"Ann","waiting":125},
            {"game":"fighter","title":"Test Fighter","version":"2.0.0","code":"MNPQRS","name":"Old"},
            {"game":"vampire","title":"Test Vampire","version":"2.1.0","code":"ABCDEF","name":"Cy"},
            {"game":"fighter","title":"Test Fighter","version":"2.1.0","code":"OOOOOO","name":"Bad"}]})")
                                       .replace("2.1.0", cps2Pinned().toLatin1());
        m_served.insert("/cps2/v1/lobby", matches);
        m_requests.clear();
        const auto unserve = qScopeGuard([this] {
            m_served.remove("/list");
            m_served.remove("/cps2/v1/lobby");
            controllers::setPlayerEnvironment({});
        });
        const QString log = data + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });

        const QString module = QStringLiteral("com.osdos.arcade");
        const QString fighterArgs = QStringLiteral("args --rom %1/tfightu.zip --eeprom %2/saves/eeprom.bin "
                                                   "--settings %2/settings.ini --fullscreen")
                                        .arg(setup.games, setup.folder + QStringLiteral("/user/Test Fighter"));
        const QString brawlerArgs = QStringLiteral("args --rom %1/tbrawl.zip --eeprom %2/saves/eeprom.bin "
                                                   "--settings %2/settings.ini --fullscreen")
                                        .arg(setup.games, setup.folder + QStringLiteral("/user/Test Brawler"));
        {
            AppCore core(data, data);
            ArcadeBackend arcade(data, data, &core, nullptr);
            arcade.setLobbyUrl(QUrl(base() + QStringLiteral("/list")));
            arcade.setRecompService(kCps2, QUrl(base() + QStringLiteral("/cps2")));
            arcade.setRecompService(QStringLiteral("sf3comp"), QUrl(base() + QStringLiteral("/sf3")));
            arcade.setRecompService(QStringLiteral("spelunkomp"), QUrl(base() + QStringLiteral("/cave")));
            arcade.setCoreInfoCommand({ coreInfo, QStringLiteral("--core-info") });
            readAll(arcade);
            QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
            QCOMPARE(arcade.netEngine(QStringLiteral("tfightu"), false), kCps2);
            QCOMPARE(arcade.netEngine(QStringLiteral("sf2"), false), QStringLiteral("fbneo"));

            // Off: nothing asked, nothing listed, nothing to host.
            arcade.refreshRooms();
            QTest::qWait(300);
            QCOMPARE(m_requests.size(), 0);
            QVERIFY(arcade.rooms().isEmpty());
            QVERIFY(!arcade.canHost(QStringLiteral("tfightu")));

            // On: both lobbies in the same refresh, CPS-2 Recomp's for its
            // protocol, with nothing else.
            arcade.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Zed"));
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
            QVERIFY(arcade.canHost(QStringLiteral("tfightu")));
            QSignalSpy ready(&arcade, &ArcadeBackend::entriesReady);
            arcade.refreshRooms();
            QTRY_COMPARE_WITH_TIMEOUT(arcade.rooms().size(), 3, 10000);
            QStringList asked;
            for (const QByteArray &request : std::as_const(m_requests)) {
                asked << QString::fromLatin1(request.left(request.indexOf("\r\n")));
                if (request.startsWith("GET /cps2")) {
                    const QByteArray lower = request.toLower();
                    QVERIFY2(!lower.contains("cookie:") && !lower.contains("authorization:") && !request.contains("Zed"),
                             request.constData());
                }
            }
            asked.sort();
            QCOMPARE(asked, QStringList({ QStringLiteral("GET /cps2/v1/lobby?protocol=%1 HTTP/1.1").arg(cps2Protocol()),
                                         QStringLiteral("GET /list HTTP/1.1") }));
            QTRY_VERIFY(ready.contains(QVariantList{ QStringLiteral("online") }));

            // RetroArch's room first, then CPS-2 Recomp's matches as its lobby
            // has them, each marked with its engine.
            const QVariantList rows = arcade.rooms();
            QCOMPARE(ids(rows, "tag"), QStringList({ "RA", "CPS2R", "CPS2R" }));
            QCOMPARE(ids(rows, "engine"), QStringList({ "fbneo", kCps2, kCps2 }));
            QCOMPARE(ids(rows, "set"), QStringList({ "sf2", "tbrawl", "tfightu" }));
            QCOMPARE(ids(rows, "host"), QStringList({ "ann", "Bo", "Ann" }));
            QCOMPARE(ids(rows, "watch"), QStringList({ "", "true", "false" }));
            const int bo = rows.at(1).toMap().value(QStringLiteral("id")).toInt();
            const int annId = rows.at(2).toMap().value(QStringLiteral("id")).toInt();
            QVERIFY(bo >= ArcadeBackend::kRecompRoomBase && annId >= ArcadeBackend::kRecompRoomBase && bo != annId);
            QVERIFY(rows.at(0).toMap().value(QStringLiteral("id")).toInt() < ArcadeBackend::kRecompRoomBase);
            const auto names = [](const QVariantList &list) { return ids(list, "name"); };
            const QString sf2 = rows.at(0).toMap().value(QStringLiteral("title")).toString();
            // Join by Code last, after every room.
            QCOMPARE(names(arcade.filterGames(QStringLiteral("online"), 0, 10)),
                     QStringList({ QStringLiteral("[RA] %1 (ann)").arg(sf2), "[CPS2R] Test Brawler (Bo)",
                                   "[CPS2R] Test Fighter (Ann)", "Join by Code" }));
            const QVariantList entries = arcade.requestEntries(QStringLiteral("online")).toList();
            QCOMPARE(names(entries), QStringList({ QStringLiteral("[RA] %1 (ann)").arg(sf2), "[CPS2R] Test Brawler (Bo)",
                                                   "[CPS2R] Test Fighter (Ann)", "RetroArch Lobby", "Join by Code" }));
            QCOMPARE(entries.constLast().toMap().value(QStringLiteral("kind")).toString(), QStringLiteral("code"));
            QCOMPARE(entries.at(1).toMap().value(QStringLiteral("detail")).toString(),
                     QStringLiteral("Under way, hosted by Bo in CPS-2 Recomp's lobby • tbrawl.zip"));
            QCOMPARE(entries.at(2).toMap().value(QStringLiteral("detail")).toString(),
                     QStringLiteral("Hosted by Ann in CPS-2 Recomp's lobby • tfightu.zip"));
            QCOMPARE(entries.at(1).toMap().value(QStringLiteral("engine")).toString(), kCps2);
            QVERIFY(entries.at(1).toMap().value(QStringLiteral("watch")).toBool());
            QVERIFY(!entries.at(0).toMap().contains(QStringLiteral("watch")));
            // Its page: what its lobby says of it, against what is here.
            const QVariantMap page = arcade.recompRoom(annId, false);
            QCOMPARE(page.value(QStringLiteral("kind")).toString(), QStringLiteral("recomp"));
            QCOMPARE(page.value(QStringLiteral("core")).toString(), QStringLiteral("CPS-2 Recomp"));
            QCOMPARE(page.value(QStringLiteral("tag")).toString(), QStringLiteral("CPS2R"));
            QCOMPARE(page.value(QStringLiteral("title")).toString(), QStringLiteral("Test Fighter"));
            QCOMPARE(page.value(QStringLiteral("file")).toString(), QStringLiteral("tfightu.zip"));
            QCOMPARE(page.value(QStringLiteral("code")).toString(), QStringLiteral("K7Q-M2X"));
            QCOMPARE(page.value(QStringLiteral("version")).toString(), cps2Pinned());
            QCOMPARE(page.value(QStringLiteral("yourVersion")).toString(), cps2Pinned());
            QCOMPARE(page.value(QStringLiteral("minutes")).toInt(), 2);
            QCOMPARE(page.value(QStringLiteral("action")).toString(), QStringLiteral("join"));
            QCOMPARE(page.value(QStringLiteral("players")).toInt(), 2);
            QVERIFY(page.value(QStringLiteral("joinable")).toBool());
            QCOMPARE(arcade.recompRoom(bo, false).value(QStringLiteral("action")).toString(), QStringLiteral("watch"));
            QCOMPARE(arcade.recompRoom(bo, false).value(QStringLiteral("players")).toInt(), 3);
            QVERIFY(arcade.recompRoom(rows.at(0).toMap().value(QStringLiteral("id")).toInt(), false).isEmpty());
            // RetroArch Lobby: RetroArch's rooms alone.
            for (const QVariant &v : arcade.lobby().value(QStringLiteral("rooms")).toList())
                QVERIFY(v.toMap().value(QStringLiteral("id")).toInt() < ArcadeBackend::kRecompRoomBase);

            // Joined by its code, watched under way, with Online Name.
            QSignalSpy finished(&arcade, &ArcadeBackend::finished);
            const auto ended = [&](const std::function<bool()> &start) {
                QFile::remove(log);
                finished.clear();
                if (!start())
                    return QStringLiteral("not started: ") + arcade.lastError();
                [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
                return finished.first().at(1).toString();
            };
            QCOMPARE(ended([&] { return arcade.joinRoom(annId); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --join K7QM2X --net-name Zed"));
            QCOMPARE(ended([&] { return arcade.joinRoom(bo); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), brawlerArgs + QStringLiteral(" --watch H4JR9T --net-name Zed"));
            QVERIFY(!arcade.joinRoom(ArcadeBackend::kRecompRoomBase + 999));
            QCOMPARE(arcade.lastError(), QStringLiteral("The game is no longer in its lobby"));

            // Hosted, in its lobby, with viewers let in; a game of more than
            // two with the two players at this machine.
            QCOMPARE(ended([&] { return arcade.hostGame(QStringLiteral("tfightu")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --host --net-list --net-name Zed --net-spectators"));
            controllers::setPlayerEnvironment({ { QStringLiteral("OSDOS_PLAYER1_GUID"), QStringLiteral("0600aaaa") },
                                                { QStringLiteral("OSDOS_PLAYER2_GUID"), QStringLiteral("0600bbbb") } });
            QCOMPARE(ended([&] { return arcade.hostGame(QStringLiteral("tbrawl")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0),
                     brawlerArgs + QStringLiteral(" --host --net-list --net-name Zed --net-spectators --net-people 2"));
            controllers::setPlayerEnvironment({});
            // With no Online Name: none, the program's own.
            arcade.onSettingChanged(module, QStringLiteral("online_name"), QString());
            QCOMPARE(ended([&] { return arcade.hostGame(QStringLiteral("tfightu")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --host --net-list --net-spectators"));
            arcade.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Zed"));
            // Recomp Input Delay chosen: online too, to a player joining as
            // to the host; Auto, nothing online, the game's own.
            arcade.onSettingChanged(module, QStringLiteral("recomp_input_delay"), QStringLiteral("3 Frames"));
            QCOMPARE(ended([&] { return arcade.hostGame(QStringLiteral("tfightu")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0),
                     fighterArgs + QStringLiteral(" --host --net-list --net-name Zed --net-spectators --launcher-net-delay 3"));
            arcade.onSettingChanged(module, QStringLiteral("recomp_input_delay"), QStringLiteral("0 Frames"));
            QCOMPARE(ended([&] { return arcade.joinRoom(annId); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --join K7QM2X --net-name Zed --launcher-net-delay 0"));
            arcade.onSettingChanged(module, QStringLiteral("recomp_input_delay"), QStringLiteral("Auto"));
            // Host Password: out of the lobby, joined by the code the game
            // shows; the password given to nothing.
            QVariantMap password = arcade.hostPassword(QStringLiteral("tfightu"));
            QVERIFY(password.value(QStringLiteral("taken")).toBool());
            QCOMPARE(password.value(QStringLiteral("note")).toString(),
                     QStringLiteral("CPS-2 Recomp takes no password: with one set, Host Online Game hosts it out of "
                                    "the lobby, joined only with the code the game shows"));
            QCOMPARE(ended([&] { return arcade.hostGame(QStringLiteral("tfightu"), QStringLiteral("s3cret")); }),
                     QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --host --net-name Zed --net-spectators"));
            QVERIFY(!contents(log).contains("s3cret"));
            // RetroArch's game: a password as it has always taken one.
            QVERIFY(arcade.hostPassword(QStringLiteral("sf2")).value(QStringLiteral("taken")).toBool());
            QCOMPARE(arcade.hostPassword(QStringLiteral("sf2")).value(QStringLiteral("note")).toString(), QString());
            // LAN Play too: none there.
            arcade.onSettingChanged(module, QStringLiteral("lan_play"), QStringLiteral("On"));
            QVERIFY(arcade.hostPassword(QStringLiteral("tfightu"))
                        .value(QStringLiteral("note"))
                        .toString()
                        .endsWith(QStringLiteral("; Host LAN Game takes none")));
            QVERIFY(!arcade.hostLanGame(QStringLiteral("tfightu"), QStringLiteral("s3cret")));
            QCOMPARE(arcade.lastError(), QStringLiteral("CPS-2 Recomp takes no password on the local network: set Host "
                                                        "Password to None to host it here"));
            arcade.onSettingChanged(module, QStringLiteral("lan_play"), QStringLiteral("Off"));

            // Read again: the ids kept while a match is listed.
            const qsizetype reads = m_requests.size();
            arcade.refreshRooms();
            QTRY_VERIFY_WITH_TIMEOUT(m_requests.size() >= reads + 2, 10000);
            QTRY_COMPARE_WITH_TIMEOUT(ids(arcade.rooms()), ids(rows), 10000);
            // Its lobby not read: said so, its matches gone, RetroArch's kept.
            m_served.remove("/cps2/v1/lobby");
            QTest::ignoreMessage(QtWarningMsg,
                                 QRegularExpression(QStringLiteral("^\\[Arcade\\] CPS-2 Recomp's lobby can't be read: .+")));
            arcade.refreshRooms();
            QTRY_COMPARE_WITH_TIMEOUT(arcade.rooms().size(), 1, 10000);
            QCOMPARE(ids(arcade.rooms(), "tag"), QStringList({ "RA" }));
            m_served.insert("/cps2/v1/lobby", matches);
            arcade.refreshRooms();
            QTRY_COMPARE_WITH_TIMEOUT(arcade.rooms().size(), 3, 10000);

            // Off: forgotten, nothing asked.
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("Off"));
            QVERIFY(arcade.rooms().isEmpty());
            QVERIFY(arcade.filterGames(QStringLiteral("online"), 0, 10).isEmpty());
            QVERIFY(arcade.recompRoom(annId, false).isEmpty());
            const qsizetype before = m_requests.size();
            arcade.refreshRooms();
            QTest::qWait(300);
            QCOMPARE(m_requests.size(), before);
            QVERIFY(!arcade.canHost(QStringLiteral("tfightu")));
        }

        // A project whose programs host none out of their lobby: a password
        // refused, saying so, nothing started.
        writeProjects(data, projectsJson().replace("\"unlisted\": true", "\"unlisted\": false"));
        AppCore core(data, data);
        ArcadeBackend arcade(data, data, &core, nullptr);
        arcade.setRecompService(kCps2, QUrl(base() + QStringLiteral("/cps2")));
        readAll(arcade);
        arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
        const QVariantMap password = arcade.hostPassword(QStringLiteral("tfightu"));
        QVERIFY(!password.value(QStringLiteral("taken")).toBool());
        QCOMPARE(password.value(QStringLiteral("note")).toString(),
                 QStringLiteral("CPS-2 Recomp can't take a password: its games are hosted for anyone to join"));
        QFile::remove(log);
        QVERIFY(!arcade.hostGame(QStringLiteral("tfightu"), QStringLiteral("s3cret")));
        QCOMPARE(arcade.lastError(), QStringLiteral("CPS-2 Recomp can't take a password: set Host Password to None to host it"));
        QVERIFY(!arcade.running());
        QVERIFY(!QFileInfo::exists(log));
    }

    // A version that kept the version before's programs of some games
    // (Spelunkomp 0.16.1): all of them go by that one's name online, as the
    // SOURCE.txt says, the release's in its own words and OSD/OS's own build
    // of them in its. A match of theirs is listed and joined by its code,
    // one named after the version installed isn't; that is the version
    // installed all the same, for the local network and its page. A
    // SOURCE.txt that says nothing of it: the version installed online too.
    void onlineVersionOfReusedPrograms() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        const QByteArray release = "Source for this version (GPL-3.0): https://github.com/example/recomp/tree/v0.16.1-beta.1\n"
                                   "The programs of the games other than one two are those of 0.16.0-beta.1: "
                                   "https://github.com/example/recomp/tree/v0.16.0-beta.1\n";
        const QByteArray own = "Built by OSD/OS from the project's own source at tag v0.16.1-beta.1\n"
                               "The project's releases of this version keep the version before's programs of\n"
                               "some games, and all of them go by that version online. So do these programs,\n"
                               "known online as 0.16.0-beta.1: https://github.com/example/recomp/tree/v0.16.0-beta.1\n";
        const QByteArray plain = "Source for this version (GPL-3.0): https://github.com/example/recomp/tree/v0.16.1-beta.1\n";
        const QTemporaryDir share;
        for (const auto &[source, online] : { std::pair{ release, "0.16.0-beta.1" }, { own, "0.16.0-beta.1" }, { plain, "" } }) {
            const QString text = recomp::packagedNotices(cps2(), share.path()) + QStringLiteral("/SOURCE.txt");
            QFile::remove(text);
            writeFile(text, source);
            QCOMPARE(recomp::packagedVersion(cps2(), share.path()), QStringLiteral("0.16.1-beta.1"));
            QCOMPARE(recomp::packagedOnlineVersion(cps2(), share.path()), QLatin1String(online));
        }

        Setup setup(true);
        const QString data = setup.data.path();
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        const QString program = recomp::programPath(cps2(), setup.folder, QStringLiteral("linux-x86_64"), QStringLiteral("fighter"));
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QString source = setup.folder + QStringLiteral("/SOURCE.txt");
        writeFile(source, release);
        QCOMPARE(recomp::installedVersion(cps2(), setup.folder, QStringLiteral("linux-x86_64")), QStringLiteral("0.16.1-beta.1"));
        QCOMPARE(recomp::installedOnlineVersion(cps2(), setup.folder, QStringLiteral("linux-x86_64")),
                 QStringLiteral("0.16.0-beta.1"));
        m_served.insert("/list", "[]");
        m_served.insert("/cps2/v1/lobby", R"({"matches":[
            {"game":"fighter","title":"Test Fighter","version":"0.16.0-beta.1","code":"K7QM2X","name":"Ann","waiting":125},
            {"game":"fighter","title":"Test Fighter","version":"0.16.1-beta.1","code":"MNPQRS","name":"Bo","waiting":60}]})");
        const auto said = [](const char *version) {
            return std::pair<int, QByteArray>{ 200, QJsonDocument(QJsonObject{ { "game", "fighter" }, { "title", "Its Title" },
                                                                               { "version", version },
                                                                               { "protocol", cps2Protocol() }, { "players", 2 } })
                                                         .toJson() };
        };
        m_answered.insert("/cps2/v1/code/K7QM2X", said("0.16.0-beta.1"));
        m_answered.insert("/cps2/v1/code/MNPQRS", said("0.16.1-beta.1"));
        const auto unserve = qScopeGuard([this] {
            m_served.remove("/list");
            m_served.remove("/cps2/v1/lobby");
            m_answered.clear();
        });
        const QString module = QStringLiteral("com.osdos.arcade");
        // The matches listed, by their hosts, and what a code answers.
        const auto look = [&](QStringList *hosts, QStringList *codes, QVariantMap *page) {
            AppCore core(data, data);
            ArcadeBackend arcade(data, data, &core, nullptr);
            arcade.setLobbyUrl(QUrl(base() + QStringLiteral("/list")));
            arcade.setRecompService(kCps2, QUrl(base() + QStringLiteral("/cps2")));
            readAll(arcade);
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
            arcade.refreshRooms();
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.rooms().isEmpty(), 10000);
            *hosts = ids(arcade.rooms(), "host");
            *page = arcade.recompRoom(arcade.rooms().at(0).toMap().value(QStringLiteral("id")).toInt(), false);
            QSignalSpy looked(&arcade, &ArcadeBackend::codeLookedUp);
            for (const QString &code : { QStringLiteral("K7QM2X"), QStringLiteral("MNPQRS") }) {
                looked.clear();
                arcade.lookUpCode(code);
                QTRY_VERIFY_WITH_TIMEOUT(!looked.isEmpty(), 10000);
                const QVariantMap answer = looked.first().at(0).toMap();
                *codes << answer.value(QStringLiteral("state")).toString()
                              + answer.value(QStringLiteral("message")).toString().prepend(QLatin1Char(' '));
            }
        };
        QStringList hosts, codes;
        QVariantMap page;
        look(&hosts, &codes, &page);
        QCOMPARE(hosts, QStringList({ "Ann" }));
        QCOMPARE(page.value(QStringLiteral("version")).toString(), QStringLiteral("0.16.0-beta.1"));
        QCOMPARE(page.value(QStringLiteral("yourVersion")).toString(), QStringLiteral("0.16.0-beta.1"));
        QVERIFY(page.value(QStringLiteral("joinable")).toBool());
        QCOMPARE(codes, QStringList({ "found ", "error The match is on CPS-2 Recomp 0.16.1-beta.1, and you have 0.16.0-beta.1: "
                                                "the two can't play together" }));

        QFile::remove(source);
        writeFile(source, plain);
        codes.clear();
        look(&hosts, &codes, &page);
        QCOMPARE(hosts, QStringList({ "Bo" }));
        QCOMPARE(codes, QStringList({ "error The match is on CPS-2 Recomp 0.16.0-beta.1, and you have 0.16.1-beta.1: "
                                      "the two can't play together",
                                      "found " }));
    }

    // Join by Code against stand-ins for the engines' services, CPS-2 Recomp
    // and SF3comp installed, Spelunkomp's list there and the engine not: the
    // row last in Online Games while Online Play is on, for the engines
    // installed, gone when it is off. A code looked up on each installed
    // engine's service as its lobby is read (the code alone, in capitals: no
    // name, no cookie, no account), nothing asked of Spelunkomp's, nor while
    // Online Play is off, nor for what isn't a code. Found: joined in its
    // program as a listed match is, by its code, with Online Name, and
    // nothing else joined by it. What stands in the way said: no match with
    // the code; another version, both named; another protocol; a game not in
    // the folder, named; the service's refusal in its words; a service that
    // can't be asked, beside no match. Known to two services: both found, in
    // the engines' order, each joined in its own program. A lookup stopped
    // answers nothing; Online Play turned off during one says so. No engine
    // installed: which ones to install. And the stand-in service an
    // engine's OSDOS_<pins>_ONLINE_URL names, asked in its place.
    void joinByCode() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(true);
        const QString data = setup.data.path();
        const QString system = QStringLiteral("linux-x86_64");
        writeSiblingCatalogs(data);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        writeSetZip(setup.games + QStringLiteral("/tstreet3.zip"), streetFiles());
        writeSetZip(setup.games + QStringLiteral("/tshoot.zip"), shooterFiles());
        const auto program = [](const QString &path) {
            writeFile(path, kFakeProgram);
            QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        };
        program(recomp::programPath(cps2(), setup.folder, system, QStringLiteral("fighter")));
        const QString sf3 = QStringLiteral("sf3comp");
        const QString cave = QStringLiteral("spelunkomp");
        const recomp::Project street = projectOf(sf3);
        const QString streetFolder = recomp::installFolder(street, data);
        writeFile(recomp::launcherPath(street, streetFolder, system), "a stand-in launcher\n");
        program(recomp::programPath(street, streetFolder, system, QStringLiteral("street")));
        const QString log = data + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        const auto unset = qScopeGuard([this] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
            qunsetenv("OSDOS_CPS2RECOMP_ONLINE_URL");
            m_answered.clear();
        });
        const QString module = QStringLiteral("com.osdos.arcade");
        const QString fighterArgs = QStringLiteral("args --rom %1/tfightu.zip --eeprom %2/saves/eeprom.bin "
                                                   "--settings %2/settings.ini --fullscreen")
                                        .arg(setup.games, setup.folder + QStringLiteral("/user/Test Fighter"));
        const QString streetArgs = QStringLiteral("args --rom %1/tstreet3.zip --eeprom %2/saves/eeprom.bin "
                                                  "--settings %2/settings.ini --fullscreen")
                                       .arg(setup.games, streetFolder + QStringLiteral("/user/Test Street III"));
        // The answers: a match of the fighter at the version installed.
        const auto said = [](const char *game, const QString &version, int protocol) {
            return std::pair<int, QByteArray>{ 200, QJsonDocument(QJsonObject{ { "game", game }, { "title", "Its Title" },
                                                                               { "version", version },
                                                                               { "protocol", protocol }, { "players", 2 } })
                                                         .toJson() };
        };
        const QString version = cps2Pinned();

        // The code's requests, whole and by their first line.
        const auto codeRequests = [this] {
            QList<QByteArray> found;
            for (const QByteArray &request : std::as_const(m_requests)) {
                if (request.contains("/v1/code/"))
                    found << request;
            }
            return found;
        };
        const auto firstLines = [&] {
            QStringList lines;
            for (const QByteArray &request : codeRequests())
                lines << QString::fromLatin1(request.left(request.indexOf("\r\n")));
            lines.sort();
            return lines;
        };
        {
            AppCore core(data, data);
            ArcadeBackend arcade(data, data, &core, nullptr);
            arcade.setLobbyUrl(QUrl(base() + QStringLiteral("/list")));
            arcade.setRecompService(kCps2, QUrl(base() + QStringLiteral("/cps2")));
            arcade.setRecompService(sf3, QUrl(base() + QStringLiteral("/sf3")));
            arcade.setRecompService(cave, QUrl(base() + QStringLiteral("/cave")));
            readAll(arcade);
            QVERIFY(arcade.recompInstalled(kCps2));
            QVERIFY(arcade.recompInstalled(sf3));
            QVERIFY(!arcade.recompInstalled(cave));
            QCOMPARE(arcade.engineOf(QStringLiteral("tstreet3")), sf3);
            m_requests.clear();
            QSignalSpy looked(&arcade, &ArcadeBackend::codeLookedUp);
            QVariantMap first;   // what lookUpCode() answers at once
            const auto lookUp = [&](const QString &typed) {
                looked.clear();
                first = arcade.lookUpCode(typed);
                if (first.value(QStringLiteral("state")).toString() != QLatin1String("looking"))
                    return first;
                if (!QTest::qWaitFor([&] { return !looked.isEmpty(); }, 10000))
                    return QVariantMap{ { QStringLiteral("state"), QStringLiteral("no answer") } };
                return looked.first().at(0).toMap();
            };
            const auto online = [&] {
                for (const QVariant &f : arcade.filters()) {
                    if (f.toMap().value(QStringLiteral("id")).toString() == QLatin1String("online"))
                        return f.toMap();
                }
                return QVariantMap();
            };
            const auto title = [](const QVariantMap &m) { return m.value(QStringLiteral("title")).toString(); };
            const auto text = [](const QVariantMap &m) { return m.value(QStringLiteral("message")).toString(); };
            QSignalSpy finished(&arcade, &ArcadeBackend::finished);
            const auto ended = [&](const std::function<bool()> &start) {
                QFile::remove(log);
                finished.clear();
                if (!start())
                    return QStringLiteral("not started: ") + arcade.lastError();
                [&] { QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000); }();
                return finished.first().at(1).toString();
            };

            // Off: no row, nothing looked up, nothing joined.
            QVERIFY(arcade.codeEngines().isEmpty());
            QVERIFY(!online().value(QStringLiteral("codeRow")).toBool());
            QVERIFY(arcade.filterGames(QStringLiteral("online"), 0, 10).isEmpty());
            QVariantMap answer = lookUp(QStringLiteral("K7Q-M2X"));
            QCOMPARE(answer.value(QStringLiteral("state")).toString(), QStringLiteral("error"));
            QCOMPARE(title(answer), QStringLiteral("Online Play Is Off"));
            QCOMPARE(text(answer), QStringLiteral("A code is looked up online: turn on Settings → Arcade → Online Play"));
            QVERIFY(!arcade.joinCode(kCps2, QStringLiteral("K7QM2X")));
            QCOMPARE(arcade.lastError(), QStringLiteral("Online Play is off: Settings → Arcade → Online Play"));

            // On: the row last, for the engines installed.
            arcade.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Zed"));
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
            QCOMPARE(arcade.codeEngines(), QStringList({ "CPS-2 Recomp", "SF3comp" }));
            QVERIFY(online().value(QStringLiteral("codeRow")).toBool());
            QCOMPARE(online().value(QStringLiteral("count")).toInt(), 1);
            const QVariantList rows = arcade.filterGames(QStringLiteral("online"), 0, 10);
            QCOMPARE(ids(rows, "name"), QStringList({ "Join by Code" }));
            QVERIFY(rows.at(0).toMap().value(QStringLiteral("joinCode")).toBool());
            const QVariantMap info = rows.at(0).toMap().value(QStringLiteral("info")).toMap();
            QCOMPARE(info.value(QStringLiteral("kind")).toString(), QStringLiteral("code"));
            QCOMPARE(info.value(QStringLiteral("engines")).toStringList(), QStringList({ "CPS-2 Recomp", "SF3comp" }));

            // What isn't a code: said so, nothing asked.
            answer = lookUp(QStringLiteral("K7Q-M20"));
            QCOMPARE(title(answer), QStringLiteral("Not a Code"));
            QCOMPARE(text(answer), QStringLiteral("A code is 6 letters and digits, as K7Q-M2X: no 0, 1, I, L or O"));
            QTest::qWait(200);
            QCOMPARE(codeRequests().size(), 0);

            // Found by CPS-2 Recomp's service: each installed engine's asked,
            // as its lobby is read, Spelunkomp's not.
            m_answered.insert("/cps2/v1/code/K7QM2X", said("fighter", version, cps2Protocol()));
            answer = lookUp(QStringLiteral("k7q m2x"));
            QCOMPARE(first.value(QStringLiteral("state")).toString(), QStringLiteral("looking"));
            QCOMPARE(first.value(QStringLiteral("code")).toString(), QStringLiteral("K7QM2X"));
            QCOMPARE(answer.value(QStringLiteral("state")).toString(), QStringLiteral("found"));
            QCOMPARE(answer.value(QStringLiteral("code")).toString(), QStringLiteral("K7QM2X"));
            QVariantList matches = answer.value(QStringLiteral("matches")).toList();
            QCOMPARE(matches.size(), 1);
            QVariantMap match = matches.at(0).toMap();
            QCOMPARE(match.value(QStringLiteral("engine")).toString(), kCps2);
            QCOMPARE(match.value(QStringLiteral("core")).toString(), QStringLiteral("CPS-2 Recomp"));
            QCOMPARE(match.value(QStringLiteral("set")).toString(), QStringLiteral("tfightu"));
            QCOMPARE(match.value(QStringLiteral("version")).toString(), version);
            QCOMPARE(match.value(QStringLiteral("players")).toInt(), 2);
            QVERIFY(match.value(QStringLiteral("title")).toString().startsWith(QStringLiteral("Test Fighter")));
            QCOMPARE(firstLines(), QStringList({ "GET /cps2/v1/code/K7QM2X HTTP/1.1", "GET /sf3/v1/code/K7QM2X HTTP/1.1" }));
            for (const QByteArray &request : codeRequests()) {
                const QByteArray lower = request.toLower();
                QVERIFY2(!lower.contains("cookie:") && !lower.contains("authorization:") && !request.contains("Zed"),
                         request.constData());
                QVERIFY2(lower.contains("\r\nuser-agent: osd-os/"), request.constData());
            }
            // Joined as a listed match is; nothing else by it.
            QCOMPARE(ended([&] { return arcade.joinCode(kCps2, QStringLiteral("K7Q-M2X")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --join K7QM2X --net-name Zed"));
            QVERIFY(!arcade.joinCode(sf3, QStringLiteral("K7QM2X")));
            QCOMPARE(arcade.lastError(), QStringLiteral("No match with the code K7Q-M2X was found to join"));
            QVERIFY(!arcade.joinCode(kCps2, QStringLiteral("ABCDEF")));
            QCOMPARE(arcade.lastError(), QStringLiteral("No match with the code ABC-DEF was found to join"));

            // No match with the code: both services' 404.
            m_requests.clear();
            answer = lookUp(QStringLiteral("ABC-DEF"));
            QCOMPARE(answer.value(QStringLiteral("state")).toString(), QStringLiteral("error"));
            QCOMPARE(title(answer), QStringLiteral("No Match With That Code"));
            QCOMPARE(text(answer), QStringLiteral("No match has the code ABC-DEF. A code lasts 30 minutes: ask the host for "
                                                  "the one their game shows now"));
            QCOMPARE(firstLines(), QStringList({ "GET /cps2/v1/code/ABCDEF HTTP/1.1", "GET /sf3/v1/code/ABCDEF HTTP/1.1" }));
            QVERIFY(!arcade.joinCode(kCps2, QStringLiteral("ABCDEF")));
            // And a service that can't be asked, beside it.
            m_answered.insert("/sf3/v1/code/ABCDEF", { 503, R"({"error":"Busy, try again."})" });
            answer = lookUp(QStringLiteral("ABCDEF"));
            QCOMPARE(text(answer), QStringLiteral("No match has the code ABC-DEF. A code lasts 30 minutes: ask the host for "
                                                  "the one their game shows now\nSF3comp's service said: Busy, try again."));
            m_answered.insert("/cps2/v1/code/ABCDEF", { 500, QByteArray() });
            answer = lookUp(QStringLiteral("ABCDEF"));
            QCOMPARE(title(answer), QStringLiteral("Service Not Reachable"));
            QStringList unreached = text(answer).split(QLatin1Char('\n'));
            unreached.sort();
            QCOMPARE(unreached,
                     QStringList({ "CPS-2 Recomp's service answered 500", "SF3comp's service said: Busy, try again." }));

            // Another version, both named; another protocol.
            m_answered.insert("/cps2/v1/code/MNPQRS", said("fighter", QStringLiteral("2.0.0"), 21));
            answer = lookUp(QStringLiteral("MNP-QRS"));
            QCOMPARE(title(answer), QStringLiteral("Another Version"));
            QCOMPARE(text(answer), QStringLiteral("The match is on CPS-2 Recomp 2.0.0, and you have %1: the two can't "
                                                  "play together").arg(version));
            QVERIFY(!arcade.joinCode(kCps2, QStringLiteral("MNPQRS")));
            m_answered.insert("/cps2/v1/code/MNPQRT", said("fighter", QStringLiteral("v") + version, 21));
            answer = lookUp(QStringLiteral("MNPQRT"));
            QCOMPARE(title(answer), QStringLiteral("Another Version"));
            QCOMPARE(text(answer), QStringLiteral("The match's CPS-2 Recomp v%1 speaks protocol 21, and yours %2: the "
                                                  "two can't play together")
                                       .arg(version)
                                       .arg(cps2Protocol()));

            // A game not in the folder, named.
            m_answered.insert("/cps2/v1/code/HJKMNP",
                              { 200, QByteArray(R"({"game":"vampire","title":"Test Vampire","version":"2.1.0","protocol":P})")
                                             .replace("2.1.0", version.toLatin1())
                                             .replace(":P}", ":" + QByteArray::number(cps2Protocol()) + "}") });
            answer = lookUp(QStringLiteral("hjk-mnp"));
            QCOMPARE(title(answer), QStringLiteral("Game Not in Your Library"));
            QCOMPARE(text(answer), QStringLiteral("The match is of Test Vampire, which isn't in your games folder or "
                                                  "hasn't passed CPS-2 Recomp's set check"));

            // The service's refusal, in its words.
            m_answered.insert("/cps2/v1/code/PQRSTU", { 409, R"({"error":"That match is full."})" });
            answer = lookUp(QStringLiteral("PQRSTU"));
            QCOMPARE(title(answer), QStringLiteral("Match Can't Be Joined"));
            QCOMPARE(text(answer), QStringLiteral("That match is full."));
            m_answered.insert("/cps2/v1/code/PQRSTU", { 409, QByteArray() });
            answer = lookUp(QStringLiteral("PQRSTU"));
            QCOMPARE(text(answer), QStringLiteral("CPS-2 Recomp's service won't let anyone join that match now"));

            // Known to two services: both, in the engines' order, each joined
            // in its own program.
            m_answered.insert("/cps2/v1/code/TWQ234", said("fighter", version, cps2Protocol()));
            m_answered.insert("/sf3/v1/code/TWQ234", said("street", street.version, street.onlineProtocol));
            answer = lookUp(QStringLiteral("TWQ-234"));
            QCOMPARE(answer.value(QStringLiteral("state")).toString(), QStringLiteral("found"));
            matches = answer.value(QStringLiteral("matches")).toList();
            QCOMPARE(ids(matches, "engine"), QStringList({ kCps2, sf3 }));
            QCOMPARE(ids(matches, "core"), QStringList({ "CPS-2 Recomp", "SF3comp" }));
            QCOMPARE(ids(matches, "set"), QStringList({ "tfightu", "tstreet3" }));
            QCOMPARE(ended([&] { return arcade.joinCode(sf3, QStringLiteral("TWQ234")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), streetArgs + QStringLiteral(" --join TWQ234 --net-name Zed"));
            QCOMPARE(ended([&] { return arcade.joinCode(kCps2, QStringLiteral("twq-234")); }), QStringLiteral("ok"));
            QCOMPARE(linesOf(log).value(0), fighterArgs + QStringLiteral(" --join TWQ234 --net-name Zed"));

            // Stopped: no answer, nothing to join.
            looked.clear();
            QCOMPARE(arcade.lookUpCode(QStringLiteral("K7QM2X")).value(QStringLiteral("state")).toString(),
                     QStringLiteral("looking"));
            arcade.cancelCodeLookup();
            QTest::qWait(300);
            QCOMPARE(looked.size(), 0);
            QVERIFY(!arcade.joinCode(kCps2, QStringLiteral("K7QM2X")));

            // Online Play turned off during one: said so; the row gone.
            looked.clear();
            QCOMPARE(arcade.lookUpCode(QStringLiteral("K7QM2X")).value(QStringLiteral("state")).toString(),
                     QStringLiteral("looking"));
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("Off"));
            QCOMPARE(looked.size(), 1);
            QCOMPARE(title(looked.first().at(0).toMap()), QStringLiteral("Online Play Is Off"));
            QTest::qWait(300);
            QCOMPARE(looked.size(), 1);
            QVERIFY(arcade.codeEngines().isEmpty());
            QVERIFY(!online().value(QStringLiteral("codeRow")).toBool());
            QVERIFY(arcade.filterGames(QStringLiteral("online"), 0, 10).isEmpty());
        }

        // The stand-in OSDOS_CPS2RECOMP_ONLINE_URL names, asked in the
        // service's place.
        {
            qputenv("OSDOS_CPS2RECOMP_ONLINE_URL", (base() + QStringLiteral("/stand-in")).toUtf8());
            AppCore core(data, data);
            ArcadeBackend arcade(data, data, &core, nullptr);
            arcade.setLobbyUrl(QUrl(base() + QStringLiteral("/list")));
            arcade.setRecompService(sf3, QUrl(base() + QStringLiteral("/sf3")));
            arcade.setRecompService(cave, QUrl(base() + QStringLiteral("/cave")));
            readAll(arcade);
            arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
            m_answered.insert("/stand-in/v1/code/K7QM2X", said("fighter", version, cps2Protocol()));
            m_requests.clear();
            QSignalSpy looked(&arcade, &ArcadeBackend::codeLookedUp);
            QCOMPARE(arcade.lookUpCode(QStringLiteral("K7QM2X")).value(QStringLiteral("state")).toString(),
                     QStringLiteral("looking"));
            QTRY_COMPARE_WITH_TIMEOUT(looked.size(), 1, 10000);
            QCOMPARE(looked.first().at(0).toMap().value(QStringLiteral("state")).toString(), QStringLiteral("found"));
            QCOMPARE(firstLines(),
                     QStringList({ "GET /sf3/v1/code/K7QM2X HTTP/1.1", "GET /stand-in/v1/code/K7QM2X HTTP/1.1" }));
            qunsetenv("OSDOS_CPS2RECOMP_ONLINE_URL");
        }

        // No engine installed that joins by code: which ones to install, the
        // row not there, nothing asked.
        QFile::remove(recomp::launcherPath(cps2(), setup.folder, system));
        QFile::remove(recomp::launcherPath(street, streetFolder, system));
        AppCore core(data, data);
        ArcadeBackend arcade(data, data, &core, nullptr);
        arcade.setLobbyUrl(QUrl(base() + QStringLiteral("/list")));
        arcade.setRecompService(kCps2, QUrl(base() + QStringLiteral("/cps2")));
        arcade.setRecompService(sf3, QUrl(base() + QStringLiteral("/sf3")));
        arcade.setRecompService(cave, QUrl(base() + QStringLiteral("/cave")));
        readAll(arcade);
        arcade.onSettingChanged(module, QStringLiteral("online_play"), QStringLiteral("On"));
        QVERIFY(!arcade.recompInstalled(kCps2));
        QVERIFY(arcade.codeEngines().isEmpty());
        QVERIFY(arcade.filterGames(QStringLiteral("online"), 0, 10).isEmpty());
        m_requests.clear();
        const QVariantMap none = arcade.lookUpCode(QStringLiteral("K7QM2X"));
        QCOMPARE(none.value(QStringLiteral("title")).toString(), QStringLiteral("No Engine Joins by Code"));
        QCOMPARE(none.value(QStringLiteral("message")).toString(),
                 QStringLiteral("Turn on CPS-2 Recomp, SF3comp, Spelunkomp or Neogecomp in Settings → Arcade to join a "
                                "match by its code"));
        QTest::qWait(200);
        QCOMPARE(codeRequests().size(), 0);
    }

    // LAN Play between two backends, a host's and another's, each with
    // CPS-2 Recomp installed and its games, on this machine's own network
    // (OSD/OS's port a free one of the test's, RetroArch's a socket that
    // answers nothing): Host LAN Game starting its program at the project's
    // port without the service, and the game announced at OSD/OS's port
    // while it runs, to a query and nothing else; the other's LAN Games
    // listing it with its engine's mark, with no FinalBurn Neo there; joined
    // at its host's address and port; under way once the host's program says
    // its match is on, then watched; Coin and Start held ending the host's
    // game, no longer announced from then on, and gone from the other's list
    // after the query it is kept through. A game of more than two hosted with
    // the people at the machine.
    void lanGames() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup host(true);
        Setup guest(true);
        for (const Setup *s : { &host, &guest }) {
            writeSetZip(s->games + QStringLiteral("/tfightu.zip"), fighterFiles());
            writeSetZip(s->games + QStringLiteral("/tbrawl.zip"), brawlerFiles());
            for (const char *game : { "fighter", "brawler" }) {
                const QString program = recomp::programPath(cps2(), s->folder, QStringLiteral("linux-x86_64"), QLatin1String(game));
                writeFile(program, kFakeProgram);
                QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            }
        }
        const QString log = host.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "net");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
            controllers::setPlayerEnvironment({});
        });
        const auto argsOf = [](const Setup &s, const char *set, const char *title) {
            return QStringLiteral("args --rom %1/%2.zip --eeprom %3/saves/eeprom.bin --settings %3/settings.ini --fullscreen")
                .arg(s.games, QLatin1String(set), s.folder + QStringLiteral("/user/") + QLatin1String(title));
        };
        const auto argsWith = [&log](const QString &word) {
            QString found;
            for (const QString &line : linesOf(log)) {
                if (line.startsWith(QStringLiteral("args ")) && line.contains(word))
                    found = line;
            }
            return found;
        };
        quint16 claimPort = 0;
        {
            QUdpSocket probe;
            QVERIFY(probe.bind(QHostAddress::LocalHost, 0));
            claimPort = probe.localPort();
        }
        QUdpSocket retroarch;
        QVERIFY(retroarch.bind(QHostAddress::LocalHost, 0));
        const QString module = QStringLiteral("com.osdos.arcade");
        ArcadeBackend hosting(host.data.path(), host.data.path(), nullptr, nullptr);
        ArcadeBackend joining(guest.data.path(), guest.data.path(), nullptr, nullptr);
        for (ArcadeBackend *arcade : { &hosting, &joining }) {
            arcade->setLanDiscovery(QStringLiteral("127.0.0.1"), retroarch.localPort());
            arcade->setLanListenTime(300);
            arcade->setLanClaimPort(claimPort);
            readAll(*arcade);
            arcade->onSettingChanged(module, QStringLiteral("lan_play"), QStringLiteral("On"));
        }
        hosting.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Ann"));
        joining.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Bo"));
        // Recomp Input Delay on Auto: a frame on the host's cable, two over
        // the Wi-Fi the machine joining is on.
        hosting.setOverWifi(false);
        joining.setOverWifi(true);
        QSignalSpy read(&joining, &ArcadeBackend::lanRoomsChanged);
        const auto ask = [&read, &joining] {
            read.clear();
            joining.refreshLanRooms();
            return read.wait(5000) || !read.isEmpty();
        };
        // LAN Games there with no FinalBurn Neo, a recomp engine playing on
        // the local network; no one hosting yet.
        QStringList top;
        for (const QVariant &v : joining.requestEntries(QStringLiteral("top")).toList())
            top << v.toMap().value(QStringLiteral("name")).toString();
        QVERIFY2(top.contains(QStringLiteral("LAN Games")), qPrintable(top.join(QLatin1Char(','))));
        QVERIFY(ask());
        QVERIFY(joining.lanRooms().isEmpty());
        QCOMPARE(joining.filterStatus(QStringLiteral("lan")).value(QStringLiteral("name")).toString(),
                 QStringLiteral("No LAN Games"));
        QVERIFY(hosting.canHostLan(QStringLiteral("tfightu")));
        QCOMPARE(hosting.netEngine(QStringLiteral("tfightu"), true), kCps2);
        // Which machine should host, for RetroArch's games alone (LAN Sync).
        hosting.setBoard(board::Family::Pi4);
        QVERIFY(!hosting.hostAdvice().isEmpty());
        QCOMPARE(hosting.hostAdvice(QStringLiteral("galaga")), hosting.hostAdvice());
        QCOMPARE(hosting.hostAdvice(QStringLiteral("tfightu")), QString());
        hosting.setBoard(board::Family::Other);

        // Hosted at the project's port without the service, and announced.
        QSignalSpy hostEnded(&hosting, &ArcadeBackend::finished);
        hosting.padHold()->setHoldMs(400);
        QVERIFY(hosting.hostLanGame(QStringLiteral("tfightu")));
        QVERIFY(hosting.announcingLan());
        QTRY_VERIFY(linesOf(log).size() >= 5);
        QCOMPARE(linesOf(log).value(0),
                 argsOf(host, "tfightu", "Test Fighter")
                     + QStringLiteral(" --host 7845 --net-service off --net-name Ann --net-spectators --launcher-net-delay 1"));
        // To a query, at OSD/OS's port, its answer; to anything else none.
        QUdpSocket asker;
        QVERIFY(asker.bind(QHostAddress::LocalHost, 0));
        asker.writeDatagram("hello", QHostAddress::LocalHost, claimPort);
        asker.writeDatagram(libretro::lanQuery(), QHostAddress::LocalHost, claimPort);
        asker.writeDatagram(recompnet::lanQuery(), QHostAddress::LocalHost, claimPort);
        QTRY_VERIFY(asker.hasPendingDatagrams());
        const std::optional<recompnet::Announcement> said = recompnet::readAnnouncement(asker.receiveDatagram().data());
        QVERIFY(said);
        QCOMPARE(said->engine, kCps2);
        QCOMPARE(said->game, QStringLiteral("fighter"));
        QCOMPARE(said->set, QStringLiteral("tfightu"));
        QCOMPARE(said->version, cps2Pinned());
        QCOMPARE(said->name, QStringLiteral("Ann"));
        QCOMPARE(said->port, 7845);
        QCOMPARE(said->players, 2);
        QVERIFY(said->spectators);
        QVERIFY(!said->playing);
        QTest::qWait(200);
        QVERIFY(!asker.hasPendingDatagrams());

        // Found by the other's LAN Games, marked with its engine.
        QVERIFY(ask());
        QVariantList rows = joining.lanRooms();
        QCOMPARE(rows.size(), 1);
        QVariantMap row = rows.first().toMap();
        const int id = row.value(QStringLiteral("id")).toInt();
        QCOMPARE(row.value(QStringLiteral("tag")).toString(), QStringLiteral("CPS2R"));
        QCOMPARE(row.value(QStringLiteral("engine")).toString(), kCps2);
        QCOMPARE(row.value(QStringLiteral("set")).toString(), QStringLiteral("tfightu"));
        QCOMPARE(row.value(QStringLiteral("host")).toString(), QStringLiteral("Ann"));
        QVERIFY(!row.value(QStringLiteral("watch")).toBool());
        QCOMPARE(row.value(QStringLiteral("detail")).toString(),
                 QStringLiteral("Hosted by Ann at 127.0.0.1 on this network • tfightu.zip • CPS-2 Recomp %1, the same as yours")
                     .arg(cps2Pinned()));
        QCOMPARE(ids(joining.filterGames(QStringLiteral("lan"), 0, 10), "name"), QStringList({ "[CPS2R] Test Fighter (Ann)" }));
        QVariantMap page = joining.recompRoom(id, true);
        QCOMPARE(page.value(QStringLiteral("address")).toString(), QStringLiteral("127.0.0.1"));
        QCOMPARE(page.value(QStringLiteral("port")).toInt(), 7845);
        QCOMPARE(page.value(QStringLiteral("action")).toString(), QStringLiteral("join"));
        QVERIFY(page.value(QStringLiteral("lan")).toBool());
        QVERIFY(page.value(QStringLiteral("joinable")).toBool());

        // Heard by a third the engine has no release for, nor any other that
        // plays on the network: LAN Games is there for it, the game listed by
        // a set of its folder the engine knows, what it needs said, and
        // neither downloaded nor joined.
        Setup without(false);
        writeFile(without.games + QStringLiteral("/tfightj.zip"));
        ArcadeBackend missing(without.data.path(), without.data.path(), nullptr, nullptr);
        missing.setLanDiscovery(QStringLiteral("127.0.0.1"), retroarch.localPort());
        missing.setLanListenTime(300);
        missing.setLanClaimPort(claimPort);
        readAll(missing);
        missing.setRecompSystem(QStringLiteral("linux"), QStringLiteral("riscv64"));
        missing.onSettingChanged(module, QStringLiteral("lan_play"), QStringLiteral("On"));
        const auto topOf = [&missing] {
            return ids(missing.requestEntries(QStringLiteral("top")).toList(), "path");
        };
        QVERIFY(!topOf().contains(QStringLiteral("lan")));
        QSignalSpy entries(&missing, &ArcadeBackend::entriesReady);
        missing.refreshLanRooms();
        QTRY_COMPARE_WITH_TIMEOUT(missing.lanRooms().size(), 1, 5000);
        QVERIFY(topOf().contains(QStringLiteral("lan")));
        QTRY_VERIFY(std::any_of(entries.cbegin(), entries.cend(), [](const QList<QVariant> &path) {
            return path.first() == QLatin1String("top");
        }));
        const QString needs = QStringLiteral("It plays in CPS-2 Recomp, which has no release for this machine");
        const QVariantMap away = missing.lanRooms().first().toMap();
        QCOMPARE(away.value(QStringLiteral("set")).toString(), QStringLiteral("tfightj"));
        QCOMPARE(away.value(QStringLiteral("detail")).toString(),
                 QStringLiteral("Hosted by Ann at 127.0.0.1 on this network • tfightj.zip • ") + needs);
        const QVariantMap info = away.value(QStringLiteral("info")).toMap();
        QVERIFY(!info.value(QStringLiteral("joinable")).toBool());
        QVERIFY(!info.value(QStringLiteral("engineHere")).toBool());
        QCOMPARE(info.value(QStringLiteral("why")).toString(), needs);
        QVERIFY(info.value(QStringLiteral("yourVersion")).toString().isEmpty());
        QVERIFY(!away.contains(QStringLiteral("get")) && !info.contains(QStringLiteral("get")));
        QVERIFY(!missing.getLanGame(away.value(QStringLiteral("id")).toInt()));
        QCOMPARE(missing.lanGame(away.value(QStringLiteral("id")).toInt()).value(QStringLiteral("error")).toString(), needs);
        QVERIFY(!missing.joinLanRoom(away.value(QStringLiteral("id")).toInt()));
        QCOMPARE(missing.lastError(), needs);
        // One there is a release for: the engine to download first, and LAN
        // Games there whether or not a game is hosted.
        missing.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        QVERIFY(topOf().contains(QStringLiteral("lan")));
        const QVariantMap had = missing.lanRooms().first().toMap();
        QVERIFY(had.value(QStringLiteral("get")).toBool());
        QCOMPARE(had.value(QStringLiteral("set")).toString(), QString());
        QCOMPARE(had.value(QStringLiteral("info")).toMap().value(QStringLiteral("get")).toMap(),
                 QVariantMap({ { QStringLiteral("size"), qint64(0) }, { QStringLiteral("files"), QStringList() },
                               { QStringLiteral("engine"), cps2().name }, { QStringLiteral("engineSize"), cps2().size } }));
        QCOMPARE(had.value(QStringLiteral("detail")).toString(),
                 QStringLiteral("Hosted by Ann at 127.0.0.1 on this network • tfightj.zip • "
                                "CPS-2 Recomp isn't installed here: it is downloaded too (%1)").arg(cps2().size));
        missing.setRecompSystem(QStringLiteral("linux"), QStringLiteral("riscv64"));
        // Without the game too: not listed.
        QVERIFY(QFile::remove(without.games + QStringLiteral("/tfightj.zip")));
        writeFile(without.games + QStringLiteral("/galaga.zip"));
        readAll(missing);
        QTRY_VERIFY_WITH_TIMEOUT(missing.lanRooms().isEmpty(), 5000);

        // Joined at its host's address and port, without the service.
        qputenv("RECOMP_MODE", "");
        QSignalSpy guestEnded(&joining, &ArcadeBackend::finished);
        QVERIFY(joining.joinLanRoom(id));
        QTRY_VERIFY_WITH_TIMEOUT(!guestEnded.isEmpty(), 10000);
        QCOMPARE(guestEnded.first().at(1).toString(), QStringLiteral("ok"));
        QCOMPARE(argsWith(QStringLiteral("--join")),
                 argsOf(guest, "tfightu", "Test Fighter")
                     + QStringLiteral(" --join 127.0.0.1:7845 --net-service off --net-name Bo --launcher-net-delay 2"));

        // Its match on, as its program says: under way, to be watched.
        writeFile(log + QStringLiteral(".on"));
        QTRY_VERIFY_WITH_TIMEOUT(ask() && joining.lanRooms().value(0).toMap().value(QStringLiteral("watch")).toBool(), 10000);
        row = joining.lanRooms().value(0).toMap();
        QCOMPARE(row.value(QStringLiteral("id")).toInt(), id);
        QCOMPARE(joining.recompRoom(id, true).value(QStringLiteral("action")).toString(), QStringLiteral("watch"));
        guestEnded.clear();
        QVERIFY(joining.joinLanRoom(id));
        QTRY_VERIFY_WITH_TIMEOUT(!guestEnded.isEmpty(), 10000);
        QCOMPARE(argsWith(QStringLiteral("--watch")),
                 argsOf(guest, "tfightu", "Test Fighter") + QStringLiteral(" --watch 127.0.0.1:7845 --net-service off --net-name Bo"));

        // Coin and Start held: the host's game played out, no longer
        // announced, and gone from the list after the query it is kept
        // through.
        QVERIFY(hosting.running());
        int pipe[2];
        QVERIFY(::pipe(pipe) == 0);
        const auto closePipe = qScopeGuard([&pipe] {
            ::close(pipe[0]);
            ::close(pipe[1]);
        });
        hosting.padHold()->adoptForTest(pipe[0], BTN_SELECT, BTN_START);
        key(pipe[1], BTN_SELECT, 1);
        key(pipe[1], BTN_START, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!hostEnded.isEmpty(), 10000);
        QCOMPARE(hostEnded.first().at(1).toString(), QStringLiteral("ok"));
        QVERIFY(linesOf(log).contains(QStringLiteral("quit")));
        QVERIFY(!hosting.announcingLan());
        asker.writeDatagram(recompnet::lanQuery(), QHostAddress::LocalHost, claimPort);
        QTest::qWait(300);
        QVERIFY(!asker.hasPendingDatagrams());
        QVERIFY(ask());
        QVERIFY(ask());
        QVERIFY(joining.lanRooms().isEmpty());

        // A game of more than two, hosted with the two players at this
        // machine; announced while it runs, and not after.
        controllers::setPlayerEnvironment({ { QStringLiteral("OSDOS_PLAYER1_GUID"), QStringLiteral("0600aaaa") },
                                            { QStringLiteral("OSDOS_PLAYER2_GUID"), QStringLiteral("0600bbbb") } });
        hostEnded.clear();
        QVERIFY(hosting.hostLanGame(QStringLiteral("tbrawl")));
        QVERIFY(hosting.announcingLan());
        QTRY_VERIFY_WITH_TIMEOUT(!hostEnded.isEmpty(), 10000);
        QCOMPARE(argsWith(QStringLiteral("tbrawl")),
                 argsOf(host, "tbrawl", "Test Brawler")
                     + QStringLiteral(" --host 7845 --net-service off --net-name Ann --net-spectators --net-people 2 --launcher-net-delay 1"));
        QVERIFY(!hosting.announcingLan());
    }

    // LAN Play's games handed on between two backends, as lanGames(): the
    // host's a clone's set, the rest of it in its parent's zip, the other
    // machine without either. Listed there of no set, to download, with what
    // there is of it (recomp::archivesOf(): the two zips it plays from, not
    // another region's beside them); had from its host, checked and ready to
    // be joined. Without the engine that is downloaded and installed first,
    // as its own page does, tried again where it failed; with an older one
    // than the host's the newer; and in a version this OSD/OS doesn't have,
    // neither, saying why. With Share Games on LAN off, or once the game has
    // ended, nothing of it is sent.
    void lanGameHandedOn() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup host(true);
        Setup guest(true);
        Setup without(false);
        const QStringList shared{ QStringLiteral("tf.05"), QStringLiteral("tf.13m"), QStringLiteral("tf.15m"),
                                  QStringLiteral("tf.01"), QStringLiteral("tf.11m") };
        writeSetZip(host.games + QStringLiteral("/tfightu.zip"), { QStringLiteral("tfu.03"), QStringLiteral("tfightu.key") });
        writeSetZip(host.games + QStringLiteral("/tfight.zip"), shared);
        writeSetZip(host.games + QStringLiteral("/tfightj.zip"), { QStringLiteral("tfj.03"), QStringLiteral("tfightj.key") });
        // What it plays from, by itself: a set whole in its own zip, that
        // alone; one that isn't whole, or a folder, none.
        const recomp::Catalog catalog = recomp::readCatalog(host.data.path() + QStringLiteral("/modules/arcade/recomp-sets.json"));
        const recomp::Game fighter = *catalog.gameOf(QStringLiteral("tfightu"));
        const auto archives = [&](const QString &set, const QString &path) {
            QStringList names;
            for (const QString &archive : recomp::archivesOf(fighter, set, path))
                names << QFileInfo(archive).fileName();
            return names;
        };
        QCOMPARE(archives(QStringLiteral("tfightu"), host.games + QStringLiteral("/tfightu.zip")),
                 QStringList({ QStringLiteral("tfightu.zip"), QStringLiteral("tfight.zip") }));
        writeSetZip(host.data.path() + QStringLiteral("/whole/tfightu.zip"), fighterFiles());
        writeSetZip(host.data.path() + QStringLiteral("/whole/tfight.zip"), shared);
        QCOMPARE(archives(QStringLiteral("tfightu"), host.data.path() + QStringLiteral("/whole/tfightu.zip")),
                 QStringList{ QStringLiteral("tfightu.zip") });
        writeSetZip(host.data.path() + QStringLiteral("/short/tfightu.zip"), { QStringLiteral("tfu.03") });
        QCOMPARE(archives(QStringLiteral("tfightu"), host.data.path() + QStringLiteral("/short/tfightu.zip")), QStringList());
        writeSetFolder(host.data.path() + QStringLiteral("/folder/tfightu"), fighterFiles());
        QCOMPARE(archives(QStringLiteral("tfightu"), host.data.path() + QStringLiteral("/folder/tfightu")), QStringList());

        for (const Setup *s : { &host, &guest }) {
            const QString program = recomp::programPath(cps2(), s->folder, QStringLiteral("linux-x86_64"), QStringLiteral("fighter"));
            writeFile(program, kFakeProgram);
            QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        }
        const QString log = host.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "net");
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
        });
        quint16 claimPort = 0;
        {
            QUdpSocket probe;
            QVERIFY(probe.bind(QHostAddress::LocalHost, 0));
            claimPort = probe.localPort();
        }
        QUdpSocket retroarch;
        QVERIFY(retroarch.bind(QHostAddress::LocalHost, 0));
        const QString module = QStringLiteral("com.osdos.arcade");
        ArcadeBackend hosting(host.data.path(), host.data.path(), nullptr, nullptr);
        ArcadeBackend joining(guest.data.path(), guest.data.path(), nullptr, nullptr);
        ArcadeBackend missing(without.data.path(), without.data.path(), nullptr, nullptr);
        for (ArcadeBackend *arcade : { &hosting, &joining, &missing }) {
            arcade->setLanDiscovery(QStringLiteral("127.0.0.1"), retroarch.localPort());
            arcade->setLanListenTime(200);
            arcade->setLanClaimPort(claimPort);
            readAll(*arcade);
            arcade->onSettingChanged(module, QStringLiteral("lan_play"), QStringLiteral("On"));
        }
        hosting.onSettingChanged(module, QStringLiteral("online_name"), QStringLiteral("Ann"));
        const auto ask = [](ArcadeBackend &arcade) {
            QSignalSpy read(&arcade, &ArcadeBackend::lanRoomsChanged);
            arcade.refreshLanRooms();
            return read.wait(5000) || !read.isEmpty();
        };
        // The host's game played out: Coin and Start held.
        hosting.padHold()->setHoldMs(400);
        QSignalSpy hostEnded(&hosting, &ArcadeBackend::finished);
        const auto endHosted = [&hosting, &hostEnded] {
            int pipe[2];
            if (::pipe(pipe) != 0)
                return false;
            hostEnded.clear();
            hosting.padHold()->adoptForTest(pipe[0], BTN_SELECT, BTN_START);
            key(pipe[1], BTN_SELECT, 1);
            key(pipe[1], BTN_START, 1);
            const bool ended = hostEnded.wait(10000) || !hostEnded.isEmpty();
            ::close(pipe[0]);
            ::close(pipe[1]);
            return ended;
        };
        // The setting off: hosted as before, nothing sent, not listed there.
        hosting.onSettingChanged(module, QStringLiteral("lan_share"), QStringLiteral("Off"));
        QVERIFY(hosting.canHostLan(QStringLiteral("tfightu")));
        QVERIFY(hosting.hostLanGame(QStringLiteral("tfightu")));
        QTest::qWait(300);
        QCOMPARE(hosting.lanFilesPort(), quint16(0));
        QVERIFY(ask(joining));
        QTest::qWait(200);
        QVERIFY(joining.lanRooms().isEmpty());
        QVERIFY(endHosted());
        hosting.onSettingChanged(module, QStringLiteral("lan_share"), QStringLiteral("On"));

        QVERIFY(hosting.hostLanGame(QStringLiteral("tfightu")));
        QTRY_COMPARE_WITH_TIMEOUT(hosting.lanFilesPort(), claimPort, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(ask(joining) && joining.lanRooms().size() == 1, 10000);
        QVariantMap row = joining.lanRooms().first().toMap();
        const int id = row.value(QStringLiteral("id")).toInt();
        QVERIFY(row.value(QStringLiteral("get")).toBool());
        QCOMPARE(row.value(QStringLiteral("set")).toString(), QString());
        QCOMPARE(row.value(QStringLiteral("title")).toString(), QStringLiteral("Test Fighter"));
        QVERIFY2(row.value(QStringLiteral("detail")).toString().contains(
                     QStringLiteral("Not in your games folder: tfightu.zip and tfight.zip, 1 MB to download")),
                 qPrintable(row.value(QStringLiteral("detail")).toString()));
        const QVariantMap page = joining.recompRoom(id, true);
        QVERIFY(!page.value(QStringLiteral("joinable")).toBool());
        const qint64 bytes = QFileInfo(host.games + QStringLiteral("/tfightu.zip")).size()
                             + QFileInfo(host.games + QStringLiteral("/tfight.zip")).size();
        QCOMPARE(page.value(QStringLiteral("get")).toMap().value(QStringLiteral("size")).toLongLong(), bytes);
        QCOMPARE(ids(joining.filterGames(QStringLiteral("lan"), 0, 10), "get"), QStringList{ QStringLiteral("true") });
        QCOMPARE(ids(joining.requestEntries(QStringLiteral("lan")).toList(), "get"), QStringList{ QStringLiteral("true") });
        QVERIFY(!joining.joinLanRoom(id));
        QVariantMap game = joining.lanGame(id);
        QCOMPARE(game.value(QStringLiteral("state")).toString(), QStringLiteral("offered"));
        QCOMPARE(game.value(QStringLiteral("files")).toStringList(),
                 QStringList({ QStringLiteral("tfightu.zip"), QStringLiteral("tfight.zip") }));

        // Without the engine: that first, then the files.
        QTRY_VERIFY_WITH_TIMEOUT(ask(missing) && missing.lanRooms().size() == 1, 10000);
        row = missing.lanRooms().first().toMap();
        const int theirs = row.value(QStringLiteral("id")).toInt();
        QVERIFY(row.value(QStringLiteral("get")).toBool());
        QVERIFY2(row.value(QStringLiteral("detail")).toString().contains(
                     QStringLiteral("tfightu.zip and tfight.zip, 1 MB to download • CPS-2 Recomp isn't installed here: "
                                    "it is downloaded too (")),
                 qPrintable(row.value(QStringLiteral("detail")).toString()));
        QCOMPARE(missing.lanGame(theirs).value(QStringLiteral("needs")).toString(), QStringLiteral("CPS-2 Recomp"));
        const QByteArray path = "/release/" + recomp::archiveName(cps2(), QStringLiteral("linux-x86_64")).toLatin1();
        QList<Item> items = release(QStringLiteral("CPS2Recomp"), QString(), cps2Pinned().toLatin1());
        items << Item{ QStringLiteral("CPS2Recomp/fighter"), kFakeProgram, 0755 };
        m_served.insert(path, gzip(tar(items)));
        const auto stateOf = [&missing, theirs] { return missing.lanGame(theirs).value(QStringLiteral("state")).toString(); };
        // Not the file expected: said as its own page says it, and tried
        // again.
        missing.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), QString(64, QLatin1Char('0')));
        QVERIFY(missing.getLanGame(theirs));
        QCOMPARE(stateOf(), QStringLiteral("engine"));
        QCOMPARE(missing.lanGameProgress().value(QStringLiteral("total")).toInt(), 100);
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(), QStringLiteral("failed"), 15000);
        QVERIFY(missing.lanGame(theirs).value(QStringLiteral("error")).toString().contains(QStringLiteral("not the file expected")));
        QVERIFY(missing.lanGame(theirs).value(QStringLiteral("again")).toBool());
        QVERIFY(!QFileInfo::exists(without.games + QStringLiteral("/tfightu.zip")));
        missing.setRecompArchive(kCps2, QUrl(base() + QString::fromLatin1(path)), sha256(m_served.value(path)));
        QStringList states;
        connect(&missing, &ArcadeBackend::lanGameChanged, &missing, [&states, &stateOf] {
            if (states.isEmpty() || states.last() != stateOf())
                states << stateOf();
        });
        QVERIFY(missing.getLanGame(theirs));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(), QStringLiteral("ready"), 20000);
        QCOMPARE(states, QStringList({ QStringLiteral("engine"), QStringLiteral("reading"), QStringLiteral("getting"),
                                       QStringLiteral("reading"), QStringLiteral("ready") }));
        QVERIFY(missing.recompInstalled(kCps2));
        QVERIFY(QFileInfo::exists(without.games + QStringLiteral("/tfight.zip")));
        QCOMPARE(missing.lanGame(theirs).value(QStringLiteral("set")).toString(), QStringLiteral("tfightu"));

        // The files here, the engine an older one than the host's: that
        // alone is downloaded, and the game is ready.
        const QString source = recomp::installFolder(cps2(), without.data.path()) + QStringLiteral("/SOURCE.txt");
        const QByteArray said = contents(source);
        writeFile(source, QByteArray(said).replace(cps2Pinned().toLatin1(), "0.0.9"));
        missing.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        QCOMPARE(stateOf(), QStringLiteral("offered"));
        QVERIFY2(missing.lanRooms().first().toMap().value(QStringLiteral("detail")).toString().endsWith(
                     QStringLiteral(" • tfightu.zip • Its CPS-2 Recomp is newer than yours, 0.0.9: it is downloaded too (%1)")
                         .arg(cps2().size)),
                 qPrintable(missing.lanRooms().first().toMap().value(QStringLiteral("detail")).toString()));
        states.clear();
        QVERIFY(missing.getLanGame(theirs));
        QTRY_COMPARE_WITH_TIMEOUT(stateOf(), QStringLiteral("ready"), 20000);
        QCOMPARE(states, QStringList({ QStringLiteral("engine"), QStringLiteral("reading"), QStringLiteral("ready") }));
        QCOMPARE(contents(source), said);

        // Had: in the folder as its host has it, on the lists, and ready.
        QSignalSpy changed(&joining, &ArcadeBackend::lanGameChanged);
        QVERIFY2(joining.getLanGame(id), qPrintable(joining.lastError()));
        QCOMPARE(joining.lanGame(id).value(QStringLiteral("state")).toString(), QStringLiteral("getting"));
        QTRY_COMPARE_WITH_TIMEOUT(joining.lanGame(id).value(QStringLiteral("state")).toString(), QStringLiteral("ready"), 15000);
        QVERIFY(changed.size() >= 3);
        for (const char *name : { "/tfightu.zip", "/tfight.zip" }) {
            QFile here(guest.games + QLatin1String(name));
            QFile there(host.games + QLatin1String(name));
            QVERIFY(here.open(QIODevice::ReadOnly) && there.open(QIODevice::ReadOnly));
            QCOMPARE(here.readAll(), there.readAll());
        }
        QVERIFY(!QFileInfo::exists(guest.games + QStringLiteral("/tfightj.zip")));
        QCOMPARE(QDir(guest.games).entryList({ QStringLiteral("*.part*") }, QDir::Files), QStringList());
        game = joining.lanGame(id);
        QCOMPARE(game.value(QStringLiteral("set")).toString(), QStringLiteral("tfightu"));
        QCOMPARE(game.value(QStringLiteral("engine")).toString(), kCps2);
        QVERIFY(!game.value(QStringLiteral("watch")).toBool());
        QVERIFY(ids(joining.filterGames(QStringLiteral("all"), 0, 10), "set").contains(QStringLiteral("tfightu")));
        row = joining.lanRooms().first().toMap();
        QVERIFY(!row.contains(QStringLiteral("get")));
        QCOMPARE(row.value(QStringLiteral("set")).toString(), QStringLiteral("tfightu"));
        qputenv("RECOMP_MODE", "");
        QSignalSpy guestEnded(&joining, &ArcadeBackend::finished);
        QVERIFY2(joining.joinLanRoom(id), qPrintable(joining.lastError()));
        QTRY_VERIFY_WITH_TIMEOUT(!guestEnded.isEmpty(), 10000);
        QCOMPARE(guestEnded.first().at(1).toString(), QStringLiteral("ok"));

        // The engine here and off: turned on for the game, with nothing to
        // download, and the game is ready.
        joining.setRecompOn(kCps2, false);
        row = joining.lanRooms().first().toMap();
        QVERIFY(row.value(QStringLiteral("get")).toBool());
        QVERIFY2(row.value(QStringLiteral("detail")).toString().endsWith(
                     QStringLiteral(" • CPS-2 Recomp is off here: it is turned on too")),
                 qPrintable(row.value(QStringLiteral("detail")).toString()));
        QVERIFY(!joining.joinLanRoom(id));
        QCOMPARE(joining.lanGame(id).value(QStringLiteral("needsSize")).toString(), QString());
        QVERIFY(joining.getLanGame(id));
        QVERIFY(joining.recompOn(kCps2) && !downloading(joining));
        QTRY_COMPARE_WITH_TIMEOUT(joining.lanGame(id).value(QStringLiteral("state")).toString(), QStringLiteral("ready"), 15000);
        QVERIFY(!joining.lanRooms().first().toMap().contains(QStringLiteral("get")));

        // The host's game over: nothing of it is sent any more.
        QVERIFY(endHosted());
        QCOMPARE(hosting.lanFilesPort(), quint16(0));

        // Hosted in a version that isn't this OSD/OS's: nothing to download
        // that would play with it, engine or files, saying so.
        writeFile(host.folder + QStringLiteral("/SOURCE.txt"), "Source: https://example.invalid/cps2recomp/tree/v9.9.9\n");
        hosting.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        QVERIFY(QDir(recomp::installFolder(cps2(), without.data.path())).removeRecursively());
        missing.setRecompSystem(QStringLiteral("linux"), QStringLiteral("x86_64"));
        qputenv("RECOMP_MODE", "net");
        QVERIFY(hosting.hostLanGame(QStringLiteral("tfightu")));
        const auto why = [&ask](ArcadeBackend &arcade) {
            const QVariantMap room = ask(arcade) ? arcade.lanRooms().value(0).toMap() : QVariantMap();
            return room.contains(QStringLiteral("get")) ? QStringLiteral("to download")
                                                        : room.value(QStringLiteral("info")).toMap().value(QStringLiteral("why")).toString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(why(joining), QStringLiteral("Its CPS-2 Recomp is 9.9.9, yours %1: the two can't play together")
                                                    .arg(cps2Pinned()), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(why(missing), QStringLiteral("Its CPS-2 Recomp is 9.9.9, and this OSD/OS has %1: "
                                                               "the two can't play together").arg(cps2Pinned()), 10000);
        QVERIFY(!missing.getLanGame(missing.lanRooms().first().toMap().value(QStringLiteral("id")).toInt()));
        QVERIFY(endHosted());
    }

    // FreeBSD's and OpenBSD's packages: CPS-2 Recomp's programs the
    // package's own build (with no game code), in <prefix>/lib/osdos/
    // cps2recomp: none while the folder holds no game's program; then
    // offered and installed with nothing downloaded, its sets checked and
    // played in it on Auto, a game's program started from there with the
    // set and full screen, its version its SOURCE.txt's tag, and nothing to
    // download or remove.
    void packaged() {
#ifndef OSDOS_MINIZIP
        QSKIP("the check reads a zip's table with minizip");
#endif
        Setup setup(false);
        writeSetZip(setup.games + QStringLiteral("/tfightu.zip"), fighterFiles());
        const QString prefix = setup.data.path() + QStringLiteral("/prefix");
        const QString programs = prefix + QStringLiteral("/lib/osdos/cps2recomp");
        QVERIFY(QDir().mkpath(programs));
        const QString log = setup.data.path() + QStringLiteral("/program.log");
        qputenv("RECOMP_LOG", log.toUtf8());
        qputenv("RECOMP_MODE", "");
        libretro::setPackagePrefix(prefix);
        const auto unset = qScopeGuard([] {
            qunsetenv("RECOMP_LOG");
            qunsetenv("RECOMP_MODE");
            libretro::setPackagePrefix(QString());
        });
        AppCore core(setup.data.path(), setup.data.path());
        ArcadeBackend arcade(setup.data.path(), setup.data.path(), &core, nullptr);
        connect(&core, &AppCore::moduleSettingChanged, &arcade, &ArcadeBackend::onSettingChanged);
        QSignalSpy options(&arcade, &ArcadeBackend::dynamicOptionsReady);
        const auto capabilities = [&] {
            options.clear();
            arcade.machineCapabilities();
            return options.value(0).value(1).toStringList();
        };
        const auto read = [&] {
            arcade.refresh();
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.scanning(), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(!arcade.recompChecking(kCps2), 10000);
        };
        arcade.setRecompSystem(QStringLiteral("freebsd"), QStringLiteral("x86_64"));
        read();
        // The folder without a game's program: none.
        writeFile(programs + QStringLiteral("/README"), "not a game's program\n");
        QVERIFY(!arcade.recompInstalled(kCps2));
        QVERIFY(!capabilities().contains(QStringLiteral("recomp_cps2recomp")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));

        // The package's programs, and the SOURCE.txt its build writes.
        const QString program = programs + QStringLiteral("/fighter");
        writeFile(program, kFakeProgram);
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        writeFile(prefix + QStringLiteral("/share/osdos/cps2recomp/SOURCE.txt"),
                  "CPS-2 Recomp 2.1.0's game programs, built by OSD/OS (scripts/build-cps2recomp.sh)\n"
                  "from https://github.com/tmcleroy/cps2recomp at tag v2.1.0, commit "
                  "8643d1ff425ff1781e96747e9029f68024069529,\n");
        read();
        QTRY_VERIFY_WITH_TIMEOUT(arcade.recompVerdict(kCps2, QStringLiteral("tfightu")), 10000);
        QVERIFY(arcade.recompInstalled(kCps2));
        QVERIFY(capabilities().contains(QStringLiteral("recomp_cps2recomp")));
        QVERIFY(arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        // Slower than an emulator, as interpreters: MAME's on Auto, and its
        // own where it is chosen, or where no emulator has the set.
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
        // Or where MAME says the game doesn't work in it.
        const QString mame = setup.data.path() + QStringLiteral("/bin/mame");
        writeFile(mame, QByteArray(kFakeMame).replace("status=\"good\"", "status=\"preliminary\""));
        arcade.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(arcade.engineOf(QStringLiteral("tfightu")), kCps2, 10000);
        writeFile(mame, kFakeMame);
        arcade.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"), 10000);
        core.save_setting(QStringLiteral("com.osdos.arcade"), QStringLiteral("engines"),
                          QVariantMap{ { QStringLiteral("tfightu"), kCps2 } });
        arcade.onSettingChanged(QStringLiteral("com.osdos.arcade"), QStringLiteral("engines"),
                                QVariantMap{ { QStringLiteral("tfightu"), kCps2 } });
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), kCps2);
        const QVariantMap info = arcade.recompInfo(kCps2);
        QVERIFY(info.value(QStringLiteral("offered")).toBool());
        QVERIFY(info.value(QStringLiteral("packaged")).toBool());
        QVERIFY(info.value(QStringLiteral("installed")).toBool());
        QVERIFY(!info.value(QStringLiteral("canDownload")).toBool());
        QCOMPARE(info.value(QStringLiteral("why")).toString(), QString());
        QCOMPARE(info.value(QStringLiteral("folder")).toString(), programs);
        QCOMPARE(info.value(QStringLiteral("version")).toString(), QStringLiteral("2.1.0"));
        QCOMPARE(info.value(QStringLiteral("games")).toInt(), 1);

        // Played from the package's folder, as a download's would be.
        QSignalSpy finished(&arcade, &ArcadeBackend::finished);
        QVERIFY(arcade.play(QStringLiteral("tfightu")));
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(), 10000);
        QCOMPARE(finished.first().at(1).toString(), QStringLiteral("ok"));
        // What it keeps in the user's own data folder, never in the
        // package's.
        const QString own = recomp::installFolder(cps2(), setup.data.path());
        QCOMPARE(linesOf(log).value(0),
                 QStringLiteral("args --rom %1/tfightu.zip --eeprom %2/saves/eeprom.bin --settings %2/settings.ini "
                                "--fullscreen")
                     .arg(setup.games, own + QStringLiteral("/user/Test Fighter")));
        QCOMPARE(linesOf(log).value(1), QStringLiteral("cwd %1").arg(programs));

        // Nothing to download or remove: the package's programs stay, and
        // what the game keeps.
        arcade.downloadRecomp(kCps2);
        QVERIFY(!downloading(arcade));
        arcade.removeRecomp(kCps2);
        QVERIFY(!removing(arcade));
        QVERIFY(QFileInfo::exists(program));
        QCOMPARE(QDir(own).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot), QStringList({ "user" }));
        QVERIFY(arcade.recompInstalled(kCps2));
        // Gone from the package: MAME's.
        QFile::remove(program);
        writeFile(programs + QStringLiteral("/brawler"), kFakeProgram);
        read();
        QVERIFY(!arcade.recompPlays(kCps2, QStringLiteral("tfightu")));
        QCOMPARE(arcade.engineOf(QStringLiteral("tfightu")), QStringLiteral("mame"));
    }

    // Where its project has no release (the BSDs, without the package's
    // programs), or the app no list of the sets it plays: Settings' row
    // dimmed (no capability), and nothing to download.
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
        QVERIFY(capabilities().contains(QStringLiteral("recomp_cps2recomp")));
        // SF3comp's and Spelunkomp's lists there too: SF3comp, with no
        // SHA-256 pinned for Linux on arm64 (its release has no archive for
        // it), not offered on a Raspberry Pi, nothing downloaded; offered on
        // the other three systems, as Spelunkomp is on all four.
        writeSiblingCatalogs(data.path());
        const QString sf3 = QStringLiteral("sf3comp");
        QStringList offered = capabilities();
        QVERIFY(!offered.contains(QStringLiteral("recomp_sf3comp")));
        QVERIFY(offered.contains(QStringLiteral("recomp_spelunkomp")));
        QVariantMap sf3Info = arcade.recompInfo(sf3);
        QCOMPARE(sf3Info.value(QStringLiteral("offered")).toBool(), false);
        QCOMPARE(sf3Info.value(QStringLiteral("canDownload")).toBool(), false);
        QCOMPARE(sf3Info.value(QStringLiteral("why")).toString(),
                 QStringLiteral("SF3comp %1 has no release for this system").arg(projectOf(sf3).version));
        arcade.downloadRecomp(sf3);
        QTRY_VERIFY(!downloading(arcade, sf3));
        QVERIFY(!QFileInfo::exists(recomp::installFolder(projectOf(sf3), data.path())));
        QVERIFY(arcade.recompInfo(QStringLiteral("spelunkomp")).value(QStringLiteral("canDownload")).toBool());
        // OSD/OS's Linux arm64 package, which brings SF3comp's programs (its
        // own build of them, with no game code): offered there, installed
        // with nothing to download, its version its SOURCE.txt's tag.
        {
            const QString prefix = data.path() + QStringLiteral("/prefix");
            const QString programs = prefix + QStringLiteral("/lib/osdos/sf3comp");
            const QString program = programs + QStringLiteral("/street");
            writeFile(program, kFakeProgram);
            QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
            writeFile(prefix + QStringLiteral("/share/osdos/sf3comp/SOURCE.txt"),
                      QStringLiteral("SF3comp %1's game programs, built by OSD/OS (scripts/build-recomp-bsd.sh)\n"
                                     "from https://github.com/tmcleroy/sf3comp at tag v%1, commit "
                                     "0123456789abcdef0123456789abcdef01234567,\n")
                          .arg(projectOf(sf3).version)
                          .toUtf8());
            libretro::setPackagePrefix(prefix);
            const auto unpackage = qScopeGuard([&arcade] {
                libretro::setPackagePrefix(QString());
                arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
            });
            arcade.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
            QVERIFY(capabilities().contains(QStringLiteral("recomp_sf3comp")));
            QVERIFY(arcade.recompInstalled(sf3));
            sf3Info = arcade.recompInfo(sf3);
            QVERIFY(sf3Info.value(QStringLiteral("offered")).toBool());
            QVERIFY(sf3Info.value(QStringLiteral("packaged")).toBool());
            QVERIFY(!sf3Info.value(QStringLiteral("canDownload")).toBool());
            QCOMPARE(sf3Info.value(QStringLiteral("why")).toString(), QString());
            QCOMPARE(sf3Info.value(QStringLiteral("folder")).toString(), programs);
            QCOMPARE(sf3Info.value(QStringLiteral("version")).toString(), projectOf(sf3).version);
        }
        QVERIFY(!capabilities().contains(QStringLiteral("recomp_sf3comp")));
        for (const auto &[os, arch] : { std::pair{ "linux", "x86_64" }, std::pair{ "windows", "x86_64" },
                                        std::pair{ "macos", "arm64" } }) {
            arcade.setRecompSystem(QLatin1String(os), QLatin1String(arch));
            offered = capabilities();
            QVERIFY2(offered.contains(QStringLiteral("recomp_sf3comp")), os);
            QVERIFY2(offered.contains(QStringLiteral("recomp_spelunkomp")), os);
            QVERIFY2(arcade.recompInfo(sf3).value(QStringLiteral("canDownload")).toBool(), os);
        }
        for (const char *os : { "freebsd", "openbsd" }) {
            arcade.setRecompSystem(QLatin1String(os), QStringLiteral("x86_64"));
            QVERIFY(!capabilities().contains(QStringLiteral("recomp_cps2recomp")));
            QVERIFY(!capabilities().contains(QStringLiteral("recomp_sf3comp")));
            QVERIFY(!capabilities().contains(QStringLiteral("recomp_spelunkomp")));
            const QVariantMap info = arcade.recompInfo(kCps2);
            QCOMPARE(info.value(QStringLiteral("offered")).toBool(), false);
            QCOMPARE(info.value(QStringLiteral("canDownload")).toBool(), false);
            QVERIFY(info.value(QStringLiteral("why")).toString().contains(QStringLiteral("BSD")));
            // TAD reComp Programs' release has their archives.
            writeFile(data.path() + QStringLiteral("/modules/arcade/tadrecomp-sets.json"),
                      QJsonDocument(QJsonObject{ { "version", projectOf(QStringLiteral("tadprograms")).version },
                                                 { "games", QJsonArray{} } })
                          .toJson());
            QVERIFY2(capabilities().contains(QStringLiteral("recomp_tadprograms")), os);
            const QVariantMap tadInfo = arcade.recompInfo(QStringLiteral("tadprograms"));
            QVERIFY2(tadInfo.value(QStringLiteral("canDownload")).toBool(), os);
            QCOMPARE(tadInfo.value(QStringLiteral("archive")).toString(),
                     QStringLiteral("TADreComp-%1-amd64.tar.gz").arg(QLatin1String(os)));
            QFile::remove(data.path() + QStringLiteral("/modules/arcade/tadrecomp-sets.json"));
        }
        // Nothing downloads there.
        arcade.downloadRecomp(kCps2);
        QTRY_VERIFY(!downloading(arcade));
        QVERIFY(!QFileInfo::exists(recomp::installFolder(cps2(), data.path())));
        // An app without the projects, or without the list of its sets:
        // not offered anywhere; no project, no page.
        QTemporaryDir bare;
        AppCore bareCore(bare.path(), bare.path());
        {
            ArcadeBackend without(bare.path(), bare.path(), &bareCore, nullptr);
            without.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
            QSignalSpy bareOptions(&without, &ArcadeBackend::dynamicOptionsReady);
            without.machineCapabilities();
            QVERIFY(!bareOptions.value(0).value(1).toStringList().contains(QStringLiteral("recomp_cps2recomp")));
            QVERIFY(without.recompProjects().isEmpty());
            QVERIFY(without.recompInfo(kCps2).isEmpty());
            QCOMPARE(without.engineName(kCps2), QString());
        }
        writeProjects(bare.path());
        {
            ArcadeBackend without(bare.path(), bare.path(), &bareCore, nullptr);
            without.setRecompSystem(QStringLiteral("linux"), QStringLiteral("arm64"));
            QSignalSpy bareOptions(&without, &ArcadeBackend::dynamicOptionsReady);
            without.machineCapabilities();
            QVERIFY(!bareOptions.value(0).value(1).toStringList().contains(QStringLiteral("recomp_cps2recomp")));
            QCOMPARE(without.recompInfo(kCps2).value(QStringLiteral("offered")).toBool(), false);
            QVERIFY(without.recompInfo(kCps2).value(QStringLiteral("why")).toString().contains(QStringLiteral("no list")));
        }

        // Its row in Settings → Arcade, the first of Modules, on or off and
        // its page, waiting on the capability.
        QFile manifest(QStringLiteral(TESTS_DIR "/../modules/arcade/manifest.json"));
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const QJsonArray rows = QJsonDocument::fromJson(manifest.readAll()).object().value(QLatin1String("settings")).toArray();
        QStringList keys;
        QJsonObject row;
        for (const QJsonValue &v : rows) {
            keys << v.toObject().value(QLatin1String("key")).toString();
            if (keys.last() == QLatin1String("recomp_on.cps2recomp"))
                row = v.toObject();
        }
        const qsizetype first = keys.indexOf(QStringLiteral("recomp_on.cps2recomp"));
        QCOMPARE(first, keys.indexOf(QStringLiteral("enabled")) + 2);
        QCOMPARE(rows.at(first - 1).toObject().value(QLatin1String("type")).toString(), QStringLiteral("section"));
        QCOMPARE(rows.at(first - 1).toObject().value(QLatin1String("label")).toString(), QStringLiteral("Modules"));
        QCOMPARE(row.value(QLatin1String("label")).toString(), QStringLiteral("CPS-2 Recomp"));
        QCOMPARE(row.value(QLatin1String("type")).toString(), QStringLiteral("module_view"));
        QCOMPARE(row.value(QLatin1String("params")).toObject().value(QLatin1String("recomp")).toString(), kCps2);
        const QJsonObject need = row.value(QLatin1String("requires_capability")).toObject();
        QCOMPARE(need.value(QLatin1String("name")).toString(), QStringLiteral("recomp_cps2recomp"));
        QCOMPARE(need.value(QLatin1String("slot")).toString(), QStringLiteral("machineCapabilities"));
        QVERIFY(!need.value(QLatin1String("reason")).toString().isEmpty());
        // Every project's in turn, in the projects' order, each on its own
        // capability, its state sent by the one slot (recompRows()).
        const QList<recomp::Project> projects = recomp::readProjects(
            QStringLiteral(TESTS_DIR "/../modules/arcade/recomp-projects.json"));
        QVERIFY(projects.size() >= 5);
        for (qsizetype i = 0; i < projects.size(); ++i) {
            const QJsonObject o = rows.at(first + i).toObject();
            const QString id = projects.at(i).id;
            const QString key = QStringLiteral("recomp_") + id;
            QCOMPARE(o.value(QLatin1String("key")).toString(), QStringLiteral("recomp_on.") + id);
            QCOMPARE(o.value(QLatin1String("label")).toString(), projects.at(i).name);
            QCOMPARE(o.value(QLatin1String("on_off")).toBool(), true);
            QCOMPARE(o.value(QLatin1String("options_source")).toString(), QStringLiteral("dynamic"));
            QCOMPARE(o.value(QLatin1String("options_slot")).toString(), QStringLiteral("recompRows"));
            QCOMPARE(o.value(QLatin1String("type")).toString(), QStringLiteral("module_view"));
            QCOMPARE(o.value(QLatin1String("params")).toObject().value(QLatin1String("recomp")).toString(), id);
            QCOMPARE(o.value(QLatin1String("requires_capability")).toObject().value(QLatin1String("name")).toString(), key);
            QCOMPARE(o.value(QLatin1String("requires_capability")).toObject().value(QLatin1String("slot")).toString(),
                     QStringLiteral("machineCapabilities"));
        }
    }
};

QTEST_GUILESS_MAIN(RecompTest)
#include "recomp_test.moc"
