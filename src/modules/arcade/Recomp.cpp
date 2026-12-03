#include "Recomp.h"
#include "../../util/FileText.h"
#include "../../util/SevenZip.h"
#include "../../util/ZipFiles.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSysInfo>
#include <QSet>
#include <algorithm>
#include <array>
#include <optional>

namespace recomp {

namespace {

const QString kLinuxArm64 = QStringLiteral("linux-arm64");
const QString kLinuxX8664 = QStringLiteral("linux-x86_64");
const QString kWindows = QStringLiteral("windows-x64");
const QString kMacos = QStringLiteral("macos");
// engines.env's keys of each system's archive's SHA-256, after the project's
// prefix.
const std::pair<QString, const char *> kShaKeys[] = {
    { kLinuxArm64, "_LINUX_ARM64_SHA256" }, { kLinuxX8664, "_LINUX_X86_64_SHA256" },
    { kWindows, "_WINDOWS_X64_SHA256" }, { kMacos, "_MACOS_SHA256" },
};

QStringList stringsOf(const QJsonValue &value) {
    QStringList list;
    for (const QJsonValue &word : value.toArray())
        list << word.toString();
    return list;
}

// A path under a folder of its own, never out of it: parts with "/"
// between them, none empty, "." or "..".
bool relativeInside(const QString &path) {
    if (path.isEmpty() || path.contains(QLatin1Char('\\')) || path.contains(QLatin1Char(':')))
        return false;
    for (const QString &part : path.split(QLatin1Char('/'))) {
        if (part.isEmpty() || part == QLatin1String(".") || part == QLatin1String(".."))
            return false;
    }
    return true;
}

} // namespace

QString pin(const QString &key) {
    // engines.env's lines as CMake passes them: KEY=value, a comma apart.
    static const QHash<QString, QString> pins = [] {
        QHash<QString, QString> out;
        for (const QString &pair : QStringLiteral(OSDOS_ENGINE_PINS).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const qsizetype equals = pair.indexOf(QLatin1Char('='));
            if (equals > 0)
                out.insert(pair.left(equals), pair.mid(equals + 1));
        }
        return out;
    }();
    return pins.value(key);
}

QList<Project> readProjects(const QString &path, QString *error) {
    QList<Project> projects;
    QJsonObject json;
    QString why;
    if (!filetext::readJsonObject(path, &json, &why)) {
        if (error)
            *error = why.isEmpty() ? QStringLiteral("%1 is not there").arg(path) : why;
        return projects;
    }
    static const QRegularExpression id(QStringLiteral("^[a-z0-9]+$"));
    for (const QJsonValue &v : json.value(QLatin1String("projects")).toArray()) {
        const QJsonObject o = v.toObject();
        Project p;
        p.id = o.value(QLatin1String("id")).toString();
        p.name = o.value(QLatin1String("name")).toString();
        p.about = o.value(QLatin1String("about")).toString();
        p.license = o.value(QLatin1String("license")).toString();
        p.size = o.value(QLatin1String("size")).toString();
        p.repo = o.value(QLatin1String("repo")).toString();
        p.pins = o.value(QLatin1String("pins")).toString();
        p.archive = o.value(QLatin1String("archive")).toString();
        p.app = o.value(QLatin1String("app")).toString();
        p.launcher = o.value(QLatin1String("launcher")).toString();
        p.romOption = o.value(QLatin1String("romOption")).toString(QStringLiteral("--rom"));
        p.sets = o.value(QLatin1String("sets")).toString();
        p.online = o.value(QLatin1String("online")).toString();
        const QJsonObject lan = o.value(QLatin1String("lan")).toObject();
        p.lanPort = lan.value(QLatin1String("port")).toInt();
        const auto words = [&lan](const char *key) {
            QStringList list;
            for (const QJsonValue &word : lan.value(QLatin1String(key)).toArray())
                list << word.toString();
            return list;
        };
        p.lanHost = words("host");
        p.lanJoin = words("join");
        p.lanWatch = words("watch");
        p.prereleases = o.value(QLatin1String("prereleases")).toBool();
        p.dataArgs = stringsOf(o.value(QLatin1String("dataArgs")));
        p.dataFolders = stringsOf(o.value(QLatin1String("dataFolders")));
        const bool foldersInside = std::all_of(p.dataFolders.cbegin(), p.dataFolders.cend(), relativeInside);
        p.version = pin(p.pins + QStringLiteral("_VERSION"));
        for (const auto &[system, key] : kShaKeys)
            p.sha256.insert(system, pin(p.pins + QLatin1String(key)));
        // The engine's id is a word of its own, never another engine's nor
        // one of the Arcade's lists' and folders' (its filter's and its
        // folder's are its id).
        static const QStringList taken{ QStringLiteral("mame"), QStringLiteral("fbneo"), QStringLiteral("auto"),
                                        QStringLiteral("all"), QStringLiteral("recent"), QStringLiteral("favorites"),
                                        QStringLiteral("search"), QStringLiteral("unknown"), QStringLiteral("vertical"),
                                        QStringLiteral("netplay"), QStringLiteral("achievements"), QStringLiteral("lan"),
                                        QStringLiteral("online"), QStringLiteral("lobby"), QStringLiteral("players"),
                                        QStringLiteral("years"), QStringLiteral("makers"), QStringLiteral("top") };
        // Its names in paths are a name each, never a path.
        const auto plain = [](const QString &name) {
            return !name.isEmpty() && !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\'))
                   && name != QLatin1String(".") && name != QLatin1String("..");
        };
        // Its folders for what it keeps in the game's own folder.
        if (!id.match(p.id).hasMatch() || taken.contains(p.id) || p.name.isEmpty() || !plain(p.archive)
            || !plain(p.launcher) || !plain(p.sets) || (!p.app.isEmpty() && !plain(p.app)) || !foldersInside) {
            qWarning("[Arcade] %s: a recomp project that isn't one (%s) is left out", qPrintable(path), qPrintable(p.id));
            continue;
        }
        if (p.version.isEmpty()) {
            qWarning("[Arcade] %s is left out: engines.env pins no %s_VERSION", qPrintable(p.name), qPrintable(p.pins));
            continue;
        }
        if (std::any_of(projects.cbegin(), projects.cend(), [&p](const Project &q) { return q.id == p.id; }))
            continue;
        projects.append(p);
    }
    return projects;
}

QString systemOf(const QString &os, const QString &arch) {
    if (os == QLatin1String("linux"))
        return arch == QLatin1String("arm64") || arch == QLatin1String("aarch64") ? kLinuxArm64
             : arch == QLatin1String("x86_64")                                    ? kLinuxX8664
                                                                                   : QString();
    if (os == QLatin1String("windows"))
        return arch == QLatin1String("x86_64") ? kWindows : QString();
    // One program for Apple silicon and Intel alike.
    if (os == QLatin1String("macos"))
        return arch == QLatin1String("arm64") || arch == QLatin1String("x86_64") ? kMacos : QString();
    return QString();
}

QString thisOs() {
#if defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_WIN)
    return QStringLiteral("windows");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux");
#elif defined(Q_OS_FREEBSD)
    return QStringLiteral("freebsd");
#elif defined(Q_OS_OPENBSD)
    return QStringLiteral("openbsd");
#else
    return QStringLiteral("other");
#endif
}

QString thisSystem() {
    return systemOf(thisOs(), QSysInfo::currentCpuArchitecture());
}

QString unavailableReason(const Project &project, const QString &os, const QString &arch) {
    if (const QString system = systemOf(os, arch); !system.isEmpty()) {
        // A release without this system's archive: nothing pinned for it.
        if (sha256Of(project, system).isEmpty())
            return QStringLiteral("%1 %2 has no release for this system").arg(project.name, project.version);
        return QString();
    }
    if (os == QLatin1String("freebsd") || os == QLatin1String("openbsd"))
        return QStringLiteral("%1's releases are for Linux, Windows and macOS, and this OSD/OS's package doesn't bring"
                              " its own build of it for the BSDs").arg(project.name);
    if (os == QLatin1String("windows"))
        return QStringLiteral("%1's release for Windows is for 64-bit Intel and AMD processors").arg(project.name);
    if (os == QLatin1String("linux"))
        return QStringLiteral("%1's releases for Linux are for arm64 and x86_64 processors").arg(project.name);
    return QStringLiteral("%1 has no release for this system").arg(project.name);
}

QString archiveName(const Project &project, const QString &system) {
    if (system == kLinuxArm64 || system == kLinuxX8664)
        return QStringLiteral("%1-%2.tar.gz").arg(project.archive, system);
    if (system == kWindows)
        return project.archive + QStringLiteral("-windows-x64.zip");
    if (system == kMacos)
        return project.archive + QStringLiteral("-macOS.zip");
    return QString();
}

QString sha256Of(const Project &project, const QString &system) {
    return project.sha256.value(system);
}

QUrl archiveUrl(const Project &project, const QString &system) {
    const QString name = archiveName(project, system);
    if (name.isEmpty() || project.repo.isEmpty())
        return QUrl();
    return QUrl(QStringLiteral("https://github.com/%1/releases/download/v%2/%3").arg(project.repo, project.version, name));
}

QString installFolder(const Project &project, const QString &dataRoot) {
    return dataRoot + QStringLiteral("/arcade/") + project.id;
}

QString programsFolder(const Project &project, const QString &installFolder, const QString &system) {
    return system == kMacos ? installFolder + QLatin1Char('/') + project.app + QStringLiteral(".app/Contents/MacOS")
                            : installFolder;
}

QString programPath(const Project &project, const QString &installFolder, const QString &system, const QString &id) {
    return programsFolder(project, installFolder, system) + QLatin1Char('/') + id
           + (system == kWindows ? QStringLiteral(".exe") : QString());
}

QString launcherPath(const Project &project, const QString &installFolder, const QString &system) {
    return programPath(project, installFolder, system, project.launcher);
}

QString archiveProgram(const Project &project, const QString &system) {
    if (system == kMacos)
        return project.app + QStringLiteral(".app/Contents/MacOS/") + project.launcher;
    if (archiveName(project, system).isEmpty())
        return QString();
    return project.launcher + (system == kWindows ? QStringLiteral(".exe") : QString());
}

namespace {

// The version a SOURCE.txt names by its source's tag: a release's
// ".../tree/v2.1.0", OSD/OS's own build's "at tag v2.1.0".
QString versionIn(const QString &source) {
    static const QRegularExpression tag(
        QStringLiteral(R"((?:/tree/|\btag )v([0-9]+(?:\.[0-9]+)+(?:-[0-9A-Za-z.]+)?))"));
    const QRegularExpressionMatch match = tag.match(QString::fromUtf8(filetext::readText(source, 4096)));
    return match.hasMatch() ? match.captured(1) : QString();
}

} // namespace

QString installedVersion(const Project &project, const QString &installFolder, const QString &system) {
    // Beside the programs; in a Mac's app, with its other notices.
    return versionIn(system == kMacos ? installFolder + QLatin1Char('/') + project.app
                                            + QStringLiteral(".app/Contents/Resources/SOURCE.txt")
                                      : installFolder + QStringLiteral("/SOURCE.txt"));
}

QString folderName(const QString &name, bool windows) {
    if (!windows)
        return name;
    static const QString refused = QStringLiteral("<>\"/\\|?*");
    QString folder;
    for (const QChar c : name) {
        if (c == QLatin1Char(':'))
            folder += QStringLiteral(" -");
        else if (c.unicode() >= 32 && !refused.contains(c))
            folder += c;
    }
    while (folder.endsWith(QLatin1Char('.')) || folder.endsWith(QLatin1Char(' ')))
        folder.chop(1);
    return folder.isEmpty() ? QStringLiteral("_") : folder;
}

QString dataFolder(const Project &project, const QString &dataRoot, const Game &game, bool windows) {
    // By its name, as its launcher has it; by its id where the list has none.
    QString name = folderName(game.name.isEmpty() ? game.id : game.name, windows);
    // Elsewhere than on Windows a name is kept as it is: one that would be a
    // path is made a name.
    if (name == QLatin1String(".") || name == QLatin1String(".."))
        name = game.id;
    name.replace(QLatin1Char('/'), QLatin1Char('-'));
    return installFolder(project, dataRoot) + QStringLiteral("/user/") + name;
}

QStringList dataArguments(const Project &project, const QString &folder) {
    QStringList args;
    for (QString arg : project.dataArgs)
        args << arg.replace(QStringLiteral("{data}"), folder);
    return args;
}

QStringList dataFolders(const Project &project, const QString &folder) {
    QStringList folders{ folder };
    for (const QString &inside : project.dataFolders)
        folders << folder + QLatin1Char('/') + inside;
    return folders;
}

QString packagedFolder(const Project &project, const QString &libraryFolder) {
    return libraryFolder + QLatin1Char('/') + project.id;
}

QString packagedNotices(const Project &project, const QString &shareFolder) {
    return shareFolder + QLatin1Char('/') + project.id;
}

QString packagedVersion(const Project &project, const QString &shareFolder) {
    return versionIn(packagedNotices(project, shareFolder) + QStringLiteral("/SOURCE.txt"));
}

QString lastError(const QString &output, const QString &gameName) {
    const QStringList lines = output.split(QLatin1Char('\n'));
    QString last;
    const QString prefix = gameName.isEmpty() ? QString() : gameName + QStringLiteral(": ");
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QString line = it->trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("ALSA lib")))
            continue;
        if (!prefix.isEmpty() && line.startsWith(prefix))
            return line.mid(prefix.size());
        if (last.isEmpty())
            last = line;
    }
    return last;
}

namespace {

QList<File> filesOf(const QJsonValue &value) {
    QList<File> files;
    for (const QJsonValue &pair : value.toArray()) {
        const QJsonArray file = pair.toArray();
        bool ok = false;
        const quint32 crc = file.at(1).toString().toUInt(&ok, 16);
        if (file.size() == 2 && ok && !file.at(0).toString().isEmpty())
            files.append({ file.at(0).toString(), crc });
    }
    return files;
}

// The archives the program looks for a set's files in beside it, in its
// order (recomp-common's ArchiveEndings()).
const char *const kEndings[] = { ".zip", ".7z" };

bool isArchive(const QString &path) {
    return path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)
           || path.endsWith(QLatin1String(".7z"), Qt::CaseInsensitive);
}

QString stampOf(const QFileInfo &info) {
    return info.exists() ? QStringLiteral("%1:%2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch())
                         : QStringLiteral("none");
}

// A place's files as the program finds them: an archive's by their CRC-32
// (or name, for a 7z's file without one), a folder's by name.
struct Place {
    QString path;
    bool folder = false;
    bool readable = false;
    QList<std::pair<QString, quint32>> files;   // name, CRC-32
    QSet<QString> withoutCrc;                   // a 7z's files its table gives no CRC of
};

Place read(const QString &path) {
    Place place;
    place.path = path;
    const QFileInfo info(path);
    if (info.isDir()) {
        place.folder = true;
        place.readable = true;
        return place;
    }
    QString error;
    if (path.endsWith(QLatin1String(".7z"), Qt::CaseInsensitive)) {
        const QList<sevenzip::Entry> entries = sevenzip::entries(path, &error);
        place.readable = error.isEmpty();
        for (const sevenzip::Entry &e : entries) {
            place.files.append({ e.name, e.hasCrc || e.size == 0 ? e.crc : 0 });
            if (!e.hasCrc && e.size > 0)
                place.withoutCrc.insert(e.name);
        }
    } else {
        const QList<zipfiles::Entry> entries = zipfiles::entries(path, &error);
        place.readable = error.isEmpty();
        for (const zipfiles::Entry &e : entries)
            place.files.append({ e.name, e.crc });
    }
    return place;
}

QString hex(quint32 crc) {
    return QStringLiteral("%1").arg(crc, 8, 16, QLatin1Char('0'));
}

// Whether file is in the places, as the program looks for it; "" when it
// is, else why not. A folder's file is read for its CRC-32 (folderCrcs
// keeps what was read).
QString find(const File &file, const QList<Place> &places, const QString &parentArchive,
             QHash<QString, std::optional<quint32>> *folderCrcs) {
    for (const Place &place : places) {
        if (place.folder)
            continue;
        for (const auto &[name, crc] : place.files) {
            const QString base = name.section(QLatin1Char('/'), -1);
            const bool byCrc = file.crc != 0 && !place.withoutCrc.contains(name);
            if (byCrc ? crc == file.crc : base == file.name)
                return QString();
        }
    }
    const auto folder = std::find_if(places.cbegin(), places.cend(), [](const Place &p) { return p.folder; });
    if (folder == places.cend())
        return QStringLiteral("The set has no %1 (CRC32 %2): it may be in %3, which should be beside it")
            .arg(file.name, hex(file.crc), parentArchive);
    const QString path = folder->path + QLatin1Char('/') + file.name;
    auto crc = folderCrcs->constFind(path);
    if (crc == folderCrcs->constEnd()) {
        QFile in(path);
        std::optional<quint32> made;
        if (in.open(QIODevice::ReadOnly))
            made = crc32Of(in.readAll());
        crc = folderCrcs->insert(path, made);
    }
    if (!crc->has_value())
        return QStringLiteral("Missing file: %1").arg(file.name);
    if (file.crc && **crc != file.crc)
        return QStringLiteral("%1 is not the file its program is made from (CRC32 %2, expected %3)")
            .arg(file.name, hex(**crc), hex(file.crc));
    return QString();
}

} // namespace

Catalog readCatalog(const QString &path, QString *error) {
    Catalog catalog;
    QJsonObject json;
    QString why;
    if (!filetext::readJsonObject(path, &json, &why)) {
        if (error)
            *error = why.isEmpty() ? QStringLiteral("%1 is not there").arg(path) : why;
        return catalog;
    }
    catalog.version = json.value(QLatin1String("version")).toString();
    for (const QJsonValue &v : json.value(QLatin1String("games")).toArray()) {
        const QJsonObject o = v.toObject();
        Game game;
        game.id = o.value(QLatin1String("id")).toString();
        game.name = o.value(QLatin1String("name")).toString();
        game.parent = o.value(QLatin1String("parent")).toString();
        game.own.set = o.value(QLatin1String("set")).toString();
        game.own.name = o.value(QLatin1String("setName")).toString();
        const QJsonObject files = o.value(QLatin1String("files")).toObject();
        game.own.program = filesOf(files.value(QLatin1String("program")));
        game.own.key = filesOf(files.value(QLatin1String("key")));
        game.graphics = filesOf(files.value(QLatin1String("graphics")));
        game.soundProgram = filesOf(files.value(QLatin1String("sound_program")));
        game.samples = filesOf(files.value(QLatin1String("samples")));
        game.cps1 = o.value(QLatin1String("board")).toString() == QLatin1String("cps1");
        game.players = o.value(QLatin1String("players")).toInt(2);
        for (const QJsonValue &b : o.value(QLatin1String("buttons")).toArray())
            game.buttons << b.toString();
        for (const QJsonValue &d : o.value(QLatin1String("display")).toArray())
            game.display << d.toString();
        const QJsonObject screen = o.value(QLatin1String("screen")).toObject();
        game.width = screen.value(QLatin1String("width")).toInt(384);
        game.height = screen.value(QLatin1String("height")).toInt(224);
        game.refresh = screen.value(QLatin1String("refresh")).toDouble();
        game.rotate = screen.value(QLatin1String("rotate")).toInt();
        for (const QJsonValue &other : o.value(QLatin1String("others")).toArray()) {
            const QJsonObject x = other.toObject();
            game.others.append({ x.value(QLatin1String("set")).toString(), x.value(QLatin1String("name")).toString(),
                                 filesOf(x.value(QLatin1String("program"))), filesOf(x.value(QLatin1String("key"))) });
        }
        // A game without its id, set or program is no game of it.
        if (game.id.isEmpty() || game.own.set.isEmpty() || game.own.program.isEmpty())
            continue;
        const int at = int(catalog.games.size());
        catalog.games.append(game);
        catalog.bySet.insert(game.own.set, at);
        for (const Variant &other : std::as_const(game.others))
            catalog.bySet.insert(other.set, at);
    }
    if (catalog.games.isEmpty() && error)
        *error = QStringLiteral("%1 lists no game").arg(path);
    return catalog;
}

quint32 crc32Of(const QByteArray &data) {
    static const std::array<quint32, 256> table = [] {
        std::array<quint32, 256> t{};
        for (quint32 i = 0; i < 256; ++i) {
            quint32 c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    quint32 crc = 0xFFFFFFFFu;
    for (const char byte : data)
        crc = table[(crc ^ static_cast<unsigned char>(byte)) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

QStringList placesOf(const Game &game, const QString &setPath) {
    QString path = setPath;
    while (path.size() > 1 && (path.endsWith(QLatin1Char('/')) || path.endsWith(QLatin1Char('\\'))))
        path.chop(1);
    const QFileInfo info(path);
    // Beside a set's archive; inside a folder, as the program looks there.
    const QString beside = info.isDir() ? path : info.absolutePath();
    QStringList places{ path };
    QStringList names{ game.own.set, game.parent };
    for (const Variant &other : game.others)
        names << other.set;
    for (const QString &name : std::as_const(names)) {
        if (name.isEmpty())
            continue;
        for (const char *ending : kEndings) {
            const QString archive = beside + QLatin1Char('/') + name + QLatin1String(ending);
            if (QFileInfo(archive).absoluteFilePath() != info.absoluteFilePath() && !places.contains(archive))
                places << archive;
        }
    }
    return places;
}

QHash<QString, QString> stampsOf(const Game &game, const QString &setPath) {
    QHash<QString, QString> stamps;
    const QStringList places = placesOf(game, setPath);
    for (const QString &place : places) {
        const QFileInfo info(place);
        if (!info.isDir()) {
            stamps.insert(place, stampOf(info));
            continue;
        }
        // A folder: each of its files, as one stamp.
        QStringList files;
        QDirIterator it(place, QDir::Files);
        while (it.hasNext()) {
            it.next();
            files << it.fileName() + QLatin1Char('=') + stampOf(it.fileInfo());
        }
        files.sort();
        stamps.insert(place, QStringLiteral("folder:") + files.join(QLatin1Char(',')));
    }
    return stamps;
}

Verdict checkSet(const Game &game, const QString &set, const QString &setPath) {
    Verdict verdict;
    verdict.stamps = stampsOf(game, setPath);
    QList<Place> places;
    const QStringList paths = placesOf(game, setPath);
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const QFileInfo info(paths.at(i));
        if (!info.exists())
            continue;
        if (i > 0 && !isArchive(paths.at(i)))
            continue;
        Place place = read(paths.at(i));
        if (!place.readable) {
            // The set's own archive unreadable: nothing of it plays. One
            // beside it the program would pass by as well.
            if (i == 0) {
                verdict.problem = QStringLiteral("%1 is not a zip or 7z file it can read").arg(info.fileName());
                return verdict;
            }
            continue;
        }
        places.append(place);
    }
    if (places.isEmpty()) {
        verdict.problem = QStringLiteral("There is no %1").arg(setPath);
        return verdict;
    }
    const QString parentArchive = (game.parent.isEmpty() ? game.own.set : game.parent) + QStringLiteral(".zip");
    QHash<QString, std::optional<quint32>> folderCrcs;
    // The program and its key: the variant the set is named for first, then
    // the game's own, then any other whose files are all there.
    const auto programOf = [&](const Variant &variant) {
        for (const File &file : variant.program) {
            const QString why = find(file, places, parentArchive, &folderCrcs);
            if (!why.isEmpty())
                return why;
        }
        // Its key, where the board has one (a CPS-2's; scripts/make-recomp-
        // sets.py lists none for a CPS-1 and refuses a CPS-2 game without).
        if (!variant.key.isEmpty()) {
            const QString why = find(variant.key.first(), places, parentArchive, &folderCrcs);
            if (!why.isEmpty())
                return why;
        }
        return QString();
    };
    QString programWhy;
    const Variant *named = nullptr;
    for (const Variant &other : game.others) {
        if (other.set == set)
            named = &other;
    }
    if (named)
        programWhy = programOf(*named);
    if (!named || !programWhy.isEmpty()) {
        const QString own = programOf(game.own);
        bool found = own.isEmpty();
        for (qsizetype i = 0; !found && i < game.others.size(); ++i)
            found = &game.others.at(i) != named && programOf(game.others.at(i)).isEmpty();
        if (!found) {
            verdict.problem = named ? programWhy : own;
            return verdict;
        }
    }
    for (const QList<File> *list : { &game.graphics, &game.soundProgram, &game.samples }) {
        for (const File &file : *list) {
            const QString why = find(file, places, parentArchive, &folderCrcs);
            if (!why.isEmpty()) {
                verdict.problem = why;
                return verdict;
            }
        }
    }
    verdict.ok = true;
    return verdict;
}

} // namespace recomp
