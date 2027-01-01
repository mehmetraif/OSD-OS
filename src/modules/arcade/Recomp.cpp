#include "Recomp.h"
#include "../../input/ControllerProfile.h"
#include "../../util/AtomicFile.h"
#include "../../util/FileText.h"
#include "../../util/GzFile.h"
#include "../../util/SevenZip.h"
#include "../../util/ZipFiles.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVersionNumber>
#include <QSysInfo>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace recomp {

namespace {

const QString kLinuxArm64 = QStringLiteral("linux-arm64");
const QString kLinuxX8664 = QStringLiteral("linux-x86_64");
const QString kWindows = QStringLiteral("windows-x64");
const QString kMacos = QStringLiteral("macos");
const QString kFreebsd = QStringLiteral("freebsd-amd64");
const QString kOpenbsd = QStringLiteral("openbsd-amd64");
// engines.env's keys of each system's archive's SHA-256, after the project's
// prefix.
const std::pair<QString, const char *> kShaKeys[] = {
    { kLinuxArm64, "_LINUX_ARM64_SHA256" }, { kLinuxX8664, "_LINUX_X86_64_SHA256" },
    { kWindows, "_WINDOWS_X64_SHA256" },    { kMacos, "_MACOS_SHA256" },
    { kFreebsd, "_FREEBSD_AMD64_SHA256" },  { kOpenbsd, "_OPENBSD_AMD64_SHA256" },
};
// The kinds of set a program may read (a row's romFormats).
const QString kZip = QStringLiteral("zip");
const QString k7z = QStringLiteral("7z");
const QString kFolder = QStringLiteral("folder");
const QStringList kFormats{ kZip, k7z, kFolder };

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

// Button 1 to 8, Coin and Start (controllers::kArcadeInputs).
constexpr int kArcadeInputs = 10;

// settings.ini's lines, as recomp-common reads them: "[section]", and
// "key = value" under it, both trimmed of spaces, tabs and "\r".
QString iniTrimmed(const QString &line) {
    qsizetype first = 0, last = line.size();
    const auto space = [](QChar c) { return c == QLatin1Char(' ') || c == QLatin1Char('\t') || c == QLatin1Char('\r'); };
    while (first < last && space(line.at(first)))
        ++first;
    while (last > first && space(line.at(last - 1)))
        --last;
    return line.mid(first, last - first);
}
bool isIniSection(const QString &line) {
    return iniTrimmed(line).startsWith(QLatin1Char('['));
}
QString iniSection(const QString &line) {
    const QString trimmed = iniTrimmed(line);
    const qsizetype end = trimmed.indexOf(QLatin1Char(']'));
    return trimmed.mid(1, end < 0 ? -1 : end - 1);
}
// The line of `key` under [section] (its first) and its value, -1 for none.
qsizetype iniFind(const QStringList &lines, const QString &section, const QString &key, QString *value = nullptr) {
    QString in;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QString &line = lines.at(i);
        if (isIniSection(line)) {
            in = iniSection(line);
            continue;
        }
        const qsizetype equals = line.indexOf(QLatin1Char('='));
        if (in == section && equals >= 0 && iniTrimmed(line.left(equals)) == key) {
            if (value)
                *value = iniTrimmed(line.mid(equals + 1));
            return i;
        }
    }
    return -1;
}
// `key = value` under [section]: its line changed, else one added after
// the section's last line that isn't blank, else the section added at the
// file's end.
void iniSet(QStringList &lines, const QString &section, const QString &key, const QString &value) {
    const QString line = key + QStringLiteral(" = ") + value;
    if (const qsizetype at = iniFind(lines, section, key); at >= 0) {
        lines[at] = line;
        return;
    }
    qsizetype end = -1;
    QString in;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (isIniSection(lines.at(i))) {
            in = iniSection(lines.at(i));
            if (in == section)
                end = i + 1;
        } else if (in == section && !iniTrimmed(lines.at(i)).isEmpty()) {
            end = i + 1;
        }
    }
    if (end >= 0) {
        lines.insert(end, line);
        return;
    }
    // (a file that ends with its line break has "" for its last line)
    const bool ended = lines.isEmpty() || lines.constLast().isEmpty();
    if (!lines.isEmpty() && lines.constLast().isEmpty())
        lines.removeLast();
    if (!lines.isEmpty() && !iniTrimmed(lines.constLast()).isEmpty())
        lines << QString();
    lines << QStringLiteral("[%1]").arg(section) << line;
    if (ended)
        lines << QString();
}

} // namespace

bool Project::readsEveryFormat() const {
    return std::all_of(kFormats.cbegin(), kFormats.cend(), [this](const QString &f) { return romFormats.contains(f); });
}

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
        p.tag = o.value(QLatin1String("tag")).toString();
        p.online = o.value(QLatin1String("online")).toString();
        const QJsonObject netplay = o.value(QLatin1String("netplay")).toObject();
        p.onlineProtocol = netplay.value(QLatin1String("protocol")).toInt();
        p.onlineHost = stringsOf(netplay.value(QLatin1String("host")));
        p.onlineListed = stringsOf(netplay.value(QLatin1String("listed")));
        p.onlineName = stringsOf(netplay.value(QLatin1String("name")));
        p.onlineSpectators = stringsOf(netplay.value(QLatin1String("spectators")));
        p.onlineJoin = stringsOf(netplay.value(QLatin1String("join")));
        p.onlineWatch = stringsOf(netplay.value(QLatin1String("watch")));
        p.people = stringsOf(netplay.value(QLatin1String("people")));
        p.netDelay = stringsOf(netplay.value(QLatin1String("delay")));
        p.onlineUnlisted = netplay.value(QLatin1String("unlisted")).toBool();
        p.onlineCodeLookup = netplay.value(QLatin1String("codeLookup")).toBool();
        const QJsonObject lan = o.value(QLatin1String("lan")).toObject();
        p.lanPort = lan.value(QLatin1String("port")).toInt();
        p.lanHost = stringsOf(lan.value(QLatin1String("host")));
        p.lanJoin = stringsOf(lan.value(QLatin1String("join")));
        p.lanWatch = stringsOf(lan.value(QLatin1String("watch")));
        // Its tag, short and plain, else its name's start.
        if (p.tag.isEmpty() || p.tag.size() > 6 || p.tag.contains(QLatin1Char('[')) || p.tag.contains(QLatin1Char(']')))
            p.tag = p.name.left(5).toUpper();
        p.prereleases = o.value(QLatin1String("prereleases")).toBool();
        p.menu = o.value(QLatin1String("menu")).toBool(true);
        // Every kind of set, where the row doesn't say.
        const QJsonValue formats = o.value(QLatin1String("romFormats"));
        p.romFormats = formats.isUndefined() ? kFormats : stringsOf(formats);
        p.dataArgs = stringsOf(o.value(QLatin1String("dataArgs")));
        p.dataFolders = stringsOf(o.value(QLatin1String("dataFolders")));
        const QJsonObject shape = o.value(QLatin1String("shape")).toObject();
        p.shapeCabinet = stringsOf(shape.value(QLatin1String("cabinet")));
        p.shapeFill = stringsOf(shape.value(QLatin1String("fill")));
        const QJsonObject turn = o.value(QLatin1String("turn")).toObject();
        p.turnBoard = stringsOf(turn.value(QLatin1String("board")));
        p.turnHalf = stringsOf(turn.value(QLatin1String("half")));
        p.fit = stringsOf(o.value(QLatin1String("fit")));
        p.crt = stringsOf(o.value(QLatin1String("crt")));
        p.piConsole = stringsOf(o.value(QLatin1String("piConsole")));
        const QJsonObject pad = o.value(QLatin1String("pad")).toObject();
        p.padSettings = pad.value(QLatin1String("settings")).toString();
        p.padActions = stringsOf(pad.value(QLatin1String("actions")));
        p.padPlayers = pad.value(QLatin1String("players")).toInt(p.padPlayers);
        p.padKeyboard = pad.value(QLatin1String("keyboard")).toBool();
        const QJsonObject tools = pad.value(QLatin1String("tools")).toObject();
        for (auto t = tools.constBegin(); t != tools.constEnd(); ++t)
            p.padTools.insert(t.key(), t.value().toString());
        // A file in the game's folder, each action and each tool's input a
        // word of the programs' own, and players OSD/OS has: else no
        // buttons written.
        static const QRegularExpression actionWord(QStringLiteral("^[a-z0-9_]*$"));
        const auto word = [](const QString &a) { return actionWord.match(a).hasMatch(); };
        const auto toolWord = [&word](const QString &a) { return !a.isEmpty() && word(a); };
        const QStringList toolNames = p.padTools.keys();
        const QStringList toolInputs = p.padTools.values();
        if (!p.padSettings.isEmpty()
            && (!relativeInside(p.padSettings) || p.padActions.size() > kArcadeInputs
                || !std::all_of(p.padActions.cbegin(), p.padActions.cend(), word)
                || !std::all_of(toolNames.cbegin(), toolNames.cend(), toolWord)
                || !std::all_of(toolInputs.cbegin(), toolInputs.cend(), toolWord)
                || p.padPlayers < 1 || p.padPlayers > kPadMostPlayers)) {
            qWarning("[Arcade] %s: its row's pad isn't one, so the players' buttons aren't written for it",
                     qPrintable(p.id));
            p.padSettings.clear();
        }
        if (p.padSettings.isEmpty()) {
            p.padActions.clear();
            p.padTools.clear();
            p.padKeyboard = false;
        }
        const bool formatsKnown = !p.romFormats.isEmpty()
                                  && std::all_of(p.romFormats.cbegin(), p.romFormats.cend(),
                                                 [](const QString &f) { return kFormats.contains(f); });
        const bool foldersInside = std::all_of(p.dataFolders.cbegin(), p.dataFolders.cend(), relativeInside);
        p.version = pin(p.pins + QStringLiteral("_VERSION"));
        for (const auto &[system, key] : kShaKeys)
            p.sha256.insert(system, pin(p.pins + QLatin1String(key)));
        // The engine's id is a word of its own, never another engine's nor
        // one of the Arcade's lists' and folders' (its filter's and its
        // folder's are its id).
        static const QStringList taken{ QStringLiteral("mame"),      QStringLiteral("fbneo"),   QStringLiteral("tadrecomp"),
                                        QStringLiteral("auto"),      QStringLiteral("all"),     QStringLiteral("recent"),
                                        QStringLiteral("favorites"), QStringLiteral("search"),  QStringLiteral("unknown"),
                                        QStringLiteral("vertical"),  QStringLiteral("netplay"), QStringLiteral("achievements"),
                                        QStringLiteral("lan"),       QStringLiteral("online"),  QStringLiteral("lobby"),
                                        QStringLiteral("players"),   QStringLiteral("years"),   QStringLiteral("makers"),
                                        QStringLiteral("top") };
        // Its names in paths are a name each, never a path.
        const auto plain = [](const QString &name) {
            return !name.isEmpty() && !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\'))
                   && name != QLatin1String(".") && name != QLatin1String("..");
        };
        // Its kinds of set known, and its folders for what it keeps in the
        // game's own folder.
        if (!id.match(p.id).hasMatch() || taken.contains(p.id) || p.name.isEmpty() || !plain(p.archive)
            || !plain(p.launcher) || !plain(p.sets) || (!p.app.isEmpty() && !plain(p.app)) || !formatsKnown
            || !foldersInside) {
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
    if (os == QLatin1String("freebsd"))
        return arch == QLatin1String("x86_64") ? kFreebsd : QString();
    if (os == QLatin1String("openbsd"))
        return arch == QLatin1String("x86_64") ? kOpenbsd : QString();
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
    const bool bsd = os == QLatin1String("freebsd") || os == QLatin1String("openbsd");
    if (const QString system = systemOf(os, arch); !system.isEmpty()) {
        // A release without this system's archive: nothing pinned for it.
        if (sha256Of(project, system).isEmpty())
            return bsd ? QStringLiteral("%1's releases are for Linux, Windows and macOS, and this OSD/OS's package"
                                        " doesn't bring its own build of it for the BSDs").arg(project.name)
                       : QStringLiteral("%1 %2 has no release for this system").arg(project.name, project.version);
        return QString();
    }
    if (bsd)
        return QStringLiteral("%1's release for %2 is for 64-bit Intel and AMD processors")
            .arg(project.name, os == QLatin1String("freebsd") ? QStringLiteral("FreeBSD") : QStringLiteral("OpenBSD"));
    if (os == QLatin1String("windows"))
        return QStringLiteral("%1's release for Windows is for 64-bit Intel and AMD processors").arg(project.name);
    if (os == QLatin1String("linux"))
        return QStringLiteral("%1's releases for Linux are for arm64 and x86_64 processors").arg(project.name);
    return QStringLiteral("%1 has no release for this system").arg(project.name);
}

QString archiveName(const Project &project, const QString &system) {
    if (system == kLinuxArm64 || system == kLinuxX8664 || system == kFreebsd || system == kOpenbsd)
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

QString packedPath(const QString &program) {
    return program + QStringLiteral(".gz");
}

bool packs(const QString &system) {
    return !system.isEmpty() && system != kMacos && !system.startsWith(QLatin1String("windows"));
}

bool hasProgram(const QString &program) {
    return QFileInfo(program).isFile() || QFileInfo(packedPath(program)).isFile();
}

// The packed programs' whole copies kept in a folder, the last played.
static constexpr int kUnpackedKept = 4;

QString readyProgram(const QString &program) {
    const QString packed = packedPath(program);
    if (!QFileInfo(packed).isFile())
        return QFileInfo(program).isFile() ? QString() : QStringLiteral("%1 isn't there").arg(program);
    // The others' copies, the last played first.
    const QFileInfo own(program);
    QFileInfoList copies;
    const QFileInfoList all = own.absoluteDir().entryInfoList({ QStringLiteral("*.gz") }, QDir::Files);
    for (const QFileInfo &entry : all) {
        const QFileInfo copy(entry.filePath().chopped(3));
        if (copy.isFile() && copy.fileName() != own.fileName())
            copies << copy;
    }
    std::sort(copies.begin(), copies.end(),
              [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
    const auto keep = [&copies](qsizetype most) {
        while (copies.size() > most)
            QFile::remove(copies.takeLast().filePath());
    };
    keep(kUnpackedKept - 1);
    if (!own.isFile()) {
        QString why = gzfile::unpack(packed, program, true);
        if (!why.isEmpty() && !copies.isEmpty()) {
            // The disk full, likely: once more with none of the others.
            keep(0);
            why = gzfile::unpack(packed, program, true);
        }
        if (!why.isEmpty())
            return why;
    }
    // When it was last played, for the next one's choice.
    QFile file(program);
    if (file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly))
        file.setFileTime(QDateTime::currentDateTime(), QFileDevice::FileModificationTime);
    return QString();
}

QStringList unpackedPrograms(const QString &folder, const QString &launcher) {
    QStringList found;
    const QFileInfoList all = QDir(folder).entryInfoList(QDir::Files | QDir::Executable | QDir::NoSymLinks, QDir::Name);
    for (const QFileInfo &entry : all) {
        if (entry.size() >= kPackedLeastBytes && entry.fileName() != launcher
            && !QFileInfo(packedPath(entry.filePath())).isFile())
            found << entry.filePath();
    }
    return found;
}

QString packProgram(const QString &program, const std::function<bool()> &go) {
    const QDateTime was = QFileInfo(program).lastModified();
    if (const QString why = gzfile::pack(program, packedPath(program), go); !why.isEmpty())
        return why;
    if (QFileInfo(program).lastModified() == was)
        QFile::remove(program);
    return QString();
}

void removeUnpacked(const QString &folder) {
    const QFileInfoList all = QDir(folder).entryInfoList({ QStringLiteral("*.gz"), QStringLiteral("*.part") }, QDir::Files);
    for (const QFileInfo &entry : all)
        QFile::remove(entry.suffix() == QLatin1String("gz") ? entry.filePath().chopped(3) : entry.filePath());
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

// The version it says the programs go by online, where it says one: a
// release's "... are those of 0.16.0-beta.1: .../tree/v0.16.0-beta.1",
// OSD/OS's own build's "known online as 0.16.0-beta.1: ...".
QString onlineVersionIn(const QString &source) {
    static const QRegularExpression online(
        QStringLiteral(R"(\b(?:are those of|online as) \S+: \S+/tree/v([0-9]+(?:\.[0-9]+)+(?:-[0-9A-Za-z.]+)?))"));
    const QRegularExpressionMatch match = online.match(QString::fromUtf8(filetext::readText(source, 4096)));
    return match.hasMatch() ? match.captured(1) : QString();
}

// A release's SOURCE.txt: beside the programs; in a Mac's app, with its
// other notices.
QString installedSource(const Project &project, const QString &installFolder, const QString &system) {
    return system == kMacos ? installFolder + QLatin1Char('/') + project.app
                                  + QStringLiteral(".app/Contents/Resources/SOURCE.txt")
                            : installFolder + QStringLiteral("/SOURCE.txt");
}

} // namespace

QString installedVersion(const Project &project, const QString &installFolder, const QString &system) {
    return versionIn(installedSource(project, installFolder, system));
}

QString installedOnlineVersion(const Project &project, const QString &installFolder, const QString &system) {
    return onlineVersionIn(installedSource(project, installFolder, system));
}

bool olderVersion(const QString &have, const QString &want) {
    // Its numbers, then a pre-release's words after the dash: none (a
    // release) after any; else each word in turn, a number's by its value
    // and before any other, the rest by their letters, and the one with
    // fewer words first where all the words they share are the same.
    static const QRegularExpression version(QStringLiteral(R"(^([0-9]+(?:\.[0-9]+)*)(?:-([0-9A-Za-z.]+))?$)"));
    const QRegularExpressionMatch a = version.match(have);
    const QRegularExpressionMatch b = version.match(want);
    if (!a.hasMatch() || !b.hasMatch())
        return false;
    if (const int numbers = QVersionNumber::compare(QVersionNumber::fromString(a.captured(1)),
                                                    QVersionNumber::fromString(b.captured(1)));
        numbers != 0)
        return numbers < 0;
    const QString pre = a.captured(2);
    const QString wanted = b.captured(2);
    if (pre.isEmpty() || wanted.isEmpty())
        return !pre.isEmpty() && wanted.isEmpty();
    const QStringList x = pre.split(QLatin1Char('.'));
    const QStringList y = wanted.split(QLatin1Char('.'));
    for (qsizetype i = 0; i < std::min(x.size(), y.size()); ++i) {
        bool xNumber = false;
        bool yNumber = false;
        const qulonglong xValue = x[i].toULongLong(&xNumber);
        const qulonglong yValue = y[i].toULongLong(&yNumber);
        if (xNumber && yNumber) {
            if (xValue != yValue)
                return xValue < yValue;
        } else if (xNumber != yNumber) {
            return xNumber;
        } else if (const int words = QString::compare(x[i], y[i]); words != 0) {
            return words < 0;
        }
    }
    return x.size() < y.size();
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
    const QString user = installFolder(project, dataRoot) + QStringLiteral("/user/");
    const QString folder = user + name;
    // The launchers of December 2026 on move a game's folder into their
    // collection's as they start: played on from there once they have.
    const QString moved = user + folderName(project.name, windows) + QStringLiteral("/Games/") + name;
    return !QFileInfo::exists(folder) && QFileInfo::exists(moved) ? moved : folder;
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

QStringList shapeArguments(const Project &project, double game, double screen, const QSize &mode, bool fill) {
    if (project.shapeCabinet.isEmpty() || project.shapeFill.isEmpty())
        return {};
    if (fill)
        return project.shapeFill;
    if (game <= 0 || screen <= 0 || mode.width() <= 0 || mode.height() <= 0)
        return {};
    // A pixel's width to its height on the glass.
    const double pixel = screen * mode.height() / mode.width();
    if (std::abs(pixel - 1.0) < 0.01)
        return {};
    // How far each is from the game's shape on the glass: the cabinet's by
    // the pixel's own, the whole screen's by the glass's.
    const double cabinet = std::abs(std::log(pixel));
    const double whole = std::abs(std::log(screen / game));
    return whole < cabinet ? project.shapeFill : project.shapeCabinet;
}

std::optional<QStringList> turnArguments(const Project &project, int rotate, int monitor) {
    if (monitor % 360 == 0)
        return QStringList();
    if (rotate % 180 == 0 || monitor % 180 == 0)
        return std::nullopt;
    const QStringList &args = (monitor - rotate) % 360 == 0 ? project.turnBoard : project.turnHalf;
    if (args.isEmpty())
        return std::nullopt;
    return args;
}

QStringList fitArguments(const Project &project, int pictureLines, int screenLines) {
    if (screenLines <= 0 || pictureLines <= screenLines)
        return {};
    return project.fit;
}

QStringList crtArguments(const Project &project, const QSize &board, double rate, const QSize &screen, double refresh) {
    // recomp-common's kSuperLeastColumns, kSuperTallLines and
    // kArcadeRateRoom (arcade_sdl.h).
    constexpr int kSuperColumns = 1920;
    constexpr int kSuperLines = 240;
    constexpr double kRateRoom = 5.0;
    if (board.isEmpty() || screen.isEmpty())
        return {};
    const bool lines = screen.height() == board.height()
                       || (board.height() < kSuperLines && screen.height() == kSuperLines);
    if (!(lines && screen.width() >= kSuperColumns) && screen != board)
        return {};
    if (rate > 0 && refresh > 0 && std::abs(refresh - rate) > kRateRoom)
        return {};
    return project.crt;
}

bool narrowPixels(double screen, const QSize &mode) {
    return screen > 0 && !mode.isEmpty() && screen * mode.height() / mode.width() < 2.0 / 3.0;
}

bool squeezed(const Project &project, double screen, const QSize &mode) {
    return project.shapeFill.isEmpty() && narrowPixels(screen, mode);
}

QStringList joinFeatures(const QStringList &arguments) {
    static const QString option = QStringLiteral("--features");
    QStringList out;
    QStringList lists;
    qsizetype at = -1;
    for (qsizetype i = 0; i < arguments.size(); ++i) {
        if (arguments.at(i) != option || i + 1 >= arguments.size()) {
            out << arguments.at(i);
            continue;
        }
        if (at < 0) {
            at = out.size();
            out << option << QString();
        }
        lists << arguments.at(++i);
    }
    if (at >= 0)
        out[at + 1] = lists.join(QLatin1Char(','));
    return out;
}

QString padInputName(const QString &token) {
    if (token.isEmpty())
        return QStringLiteral("none");
    if (token == QLatin1String("lefttrigger+") || token == QLatin1String("righttrigger+"))
        return token.chopped(1);
    if (token.endsWith(QLatin1Char('+')) || token.endsWith(QLatin1Char('-')))
        return QStringLiteral("none");
    return token;
}

QString withPadButtons(const QString &ini, const Project &project, const QList<QStringList> &players,
                       const QStringList &guids, const PadWritten &before, PadWritten *after) {
    PadWritten written;
    if (project.padActions.isEmpty()) {
        if (after)
            *after = written;
        return ini;
    }
    // Its line breaks kept as they are (Windows' "\r\n" too).
    const QString eol = ini.contains(QLatin1String("\r\n")) ? QStringLiteral("\r\n") : QStringLiteral("\n");
    QStringList lines = ini.isEmpty() ? QStringList() : ini.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        if (line.endsWith(QLatin1Char('\r')))
            line.chop(1);
    }
    // A section's lines as OSD/OS has them now; those it wrote before and
    // no more taken away where still as written.
    QSet<QString> done;
    const auto put = [&lines, &before, &written, &done](const QString &section, const QMap<QString, QString> &now) {
        for (auto it = now.cbegin(); it != now.cend(); ++it)
            iniSet(lines, section, it.key(), it.value());
        const QMap<QString, QString> was = before.value(section);
        for (auto it = was.cbegin(); it != was.cend(); ++it) {
            QString value;
            const qsizetype at = now.contains(it.key()) ? -1 : iniFind(lines, section, it.key(), &value);
            if (at >= 0 && value == it.value())
                lines.removeAt(at);
        }
        if (!now.isEmpty())
            written.insert(section, now);
        done.insert(section);
    };
    for (int p = 0; p < project.padPlayers; ++p) {
        const QString section = QStringLiteral("gamepad%1").arg(p + 1);
        const QStringList inputs = players.value(p);
        QMap<QString, QString> now;
        if (!inputs.isEmpty()) {
            for (qsizetype i = 0; i < project.padActions.size(); ++i) {
                if (!project.padActions.at(i).isEmpty())
                    now.insert(project.padActions.at(i), padInputName(inputs.value(i)));
            }
            // A tool on an input the player's Game Buttons take would fire
            // with the button (Coin on the left shoulder, as the Saturn
            // layout has it, would also jump back to the practice point), so
            // it is bound to nothing for this player while they do; OSD/OS's
            // line for it is taken back, as any other, once the layout no
            // longer needs it. A line of the player's own that binds the tool
            // elsewhere than the programs do is the player's choice, made in
            // the launcher's Controllers page, and is left as it is; one that
            // binds it where the programs do (that page writes a line for
            // every action) counts as none.
            QSet<QString> taken;
            for (const QString &input : std::as_const(now)) {
                if (input != QLatin1String("none"))
                    taken.insert(input);
            }
            const QMap<QString, QString> was = before.value(section);
            for (auto t = project.padTools.cbegin(); t != project.padTools.cend(); ++t) {
                if (now.contains(t.key()))
                    continue;
                QString inFile;
                const bool playersOwn = iniFind(lines, section, t.key(), &inFile) >= 0
                                        && !(was.contains(t.key()) && was.value(t.key()) == inFile);
                if (playersOwn && inFile != t.value())
                    continue;
                if (taken.contains(t.value()))
                    now.insert(t.key(), QStringLiteral("none"));
            }
        }
        put(section, now);
    }
    // A keyboard's keys for players 1 to 4 as MAME has them
    // (controllers::arcadeKeysSdl()), where the programs read
    // recomp-common's [keyboard<n>]: each direction, and each of the row's
    // actions on the key MAME gives that Button, Coin or Start ("none" for
    // one MAME gives the player none of), so that a game plays with the same
    // keys in every engine. The programs' own keys (rewind on R, the zoom on
    // Left Shift, the service switch on 9) give way to a key a player has.
    if (project.padKeyboard) {
        static constexpr const char *kDirections[] = { "up", "down", "left", "right" };
        const auto keyName = [](const QString &key) { return key.isEmpty() ? QStringLiteral("none") : key; };
        for (int p = 0; p < project.padPlayers && p < controllers::kKeyPlayers; ++p) {
            const QStringList keys = controllers::arcadeKeysSdl(p + 1);
            QMap<QString, QString> now;
            for (int d = 0; d < 4; ++d)
                now.insert(QLatin1String(kDirections[d]), keyName(keys.value(d)));
            for (qsizetype i = 0; i < project.padActions.size(); ++i) {
                if (!project.padActions.at(i).isEmpty())
                    now.insert(project.padActions.at(i), keyName(keys.value(4 + i)));
            }
            put(QStringLiteral("keyboard%1").arg(p + 1), now);
        }
    }
    // A player past the row's players that OSD/OS wrote for before (a row
    // that read more), or a keyboard a row no longer has: its lines taken
    // back as any others are.
    for (auto s = before.cbegin(); s != before.cend(); ++s) {
        if ((s.key().startsWith(QLatin1String("gamepad")) || s.key().startsWith(QLatin1String("keyboard")))
            && !done.contains(s.key()))
            put(s.key(), {});
    }
    // Which pad is which player's, by its GUID as SDL names it (a second of
    // the same kind as the programs number it, "-2"); a pad not named goes
    // to the first player without one, as the programs do by themselves.
    QMap<QString, QString> pads;
    QHash<QString, int> kinds;
    for (int p = 0; p < project.padPlayers && p < guids.size(); ++p) {
        const QString guid = guids.at(p).trimmed().toLower();
        if (guid.isEmpty())
            continue;
        const int nth = ++kinds[guid];
        pads.insert(nth == 1 ? guid : guid + QLatin1Char('-') + QString::number(nth), QString::number(p + 1));
    }
    put(QStringLiteral("controllers"), pads);
    if (after)
        *after = written;
    return lines.join(eol);
}

QString padWrittenPath(const QString &folder) {
    return folder + QStringLiteral("/osdos-buttons.json");
}

bool writePadButtons(const Project &project, const QString &folder, const QList<QStringList> &players,
                     const QStringList &guids, QString *error) {
    if (project.padSettings.isEmpty())
        return true;
    const QString path = folder + QLatin1Char('/') + project.padSettings;
    const QString keptPath = padWrittenPath(folder);
    PadWritten before;
    QJsonObject kept;
    filetext::readJsonObject(keptPath, &kept);
    for (auto s = kept.constBegin(); s != kept.constEnd(); ++s) {
        const QJsonObject actions = s.value().toObject();
        for (auto a = actions.constBegin(); a != actions.constEnd(); ++a)
            before[s.key()].insert(a.key(), a.value().toString());
    }
    const QString ini = QString::fromUtf8(filetext::readText(path));
    PadWritten after;
    const QString text = withPadButtons(ini, project, players, guids, before, &after);
    if (text != ini && !writeFileAtomically(path, text.toUtf8())) {
        if (error)
            *error = QStringLiteral("%1 couldn't be written").arg(path);
        return false;
    }
    if (after != before) {
        QJsonObject out;
        for (auto s = after.cbegin(); s != after.cend(); ++s) {
            QJsonObject actions;
            for (auto a = s.value().cbegin(); a != s.value().cend(); ++a)
                actions.insert(a.key(), a.value());
            out.insert(s.key(), actions);
        }
        const bool saved = after.isEmpty() ? (!QFileInfo::exists(keptPath) || QFile::remove(keptPath))
                                           : writeFileAtomically(keptPath, QJsonDocument(out).toJson());
        if (!saved) {
            if (error)
                *error = QStringLiteral("%1 couldn't be written").arg(keptPath);
            return false;
        }
    }
    return true;
}

QList<QPair<QString, QString>> menuEnvironment(const Project &project, const QStringList &selectInputs,
                                               bool jammaStick, const QProcessEnvironment &environment) {
    QList<QPair<QString, QString>> entries;
    if (!project.menu)
        return entries;
    // (the bottom one beside it confirms already, as the menu has it)
    const bool east = selectInputs.contains(QLatin1String("b")) && !selectInputs.contains(QLatin1String("a"));
    if (east && environment.value(QStringLiteral("RECOMP_MENU_CONFIRM")).isEmpty())
        entries << qMakePair(QStringLiteral("RECOMP_MENU_CONFIRM"), QStringLiteral("east"));
    if (jammaStick && environment.value(QStringLiteral("RECOMP_MENU_TABS")).isEmpty())
        entries << qMakePair(QStringLiteral("RECOMP_MENU_TABS"), QStringLiteral("0"));
    return entries;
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

QString packagedOnlineVersion(const Project &project, const QString &shareFolder) {
    return onlineVersionIn(packagedNotices(project, shareFolder) + QStringLiteral("/SOURCE.txt"));
}

QString lastError(const QString &output, const QString &gameName) {
    // What a program says of its sets as it starts, which is no reason:
    // "the set <set> (<its name>)", "the set <set> too (...)" for a second
    // game's set it reads, and "without <set> (...): why" for one it goes on
    // without (Marvel Super Heroes vs. Street Fighter's Cyberbots).
    static const QRegularExpression note(QStringLiteral("^(the set \\S+( too)? \\(.*\\)|without \\S+ \\(.*\\): .*)$"));
    const QStringList lines = output.split(QLatin1Char('\n'));
    QString last;
    const QString prefix = gameName.isEmpty() ? QString() : gameName + QStringLiteral(": ");
    for (auto it = lines.crbegin(); it != lines.crend(); ++it) {
        const QString line = it->trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1String("ALSA lib")))
            continue;
        if (!prefix.isEmpty() && line.startsWith(prefix)) {
            if (note.match(line.mid(prefix.size())).hasMatch())
                continue;
            return line.mid(prefix.size());
        }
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
        if ((file.size() == 2 || file.size() == 3) && ok && !file.at(0).toString().isEmpty())
            files.append({ file.at(0).toString(), crc, file.at(2).toString().toLatin1() });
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
    // The SHA-1 of its files with those CRC-32s a file with a SHA-1 is
    // looked for by, by name, read as the first of them is.
    mutable std::optional<QHash<QString, QByteArray>> sums;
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

QByteArray sha1Of(const QByteArray &data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

// The SHA-1 of an archive's file with the CRC-32 of one that has its own in
// the list (withSums: all of those of the game), "" for one that can't be
// read. All of the archive's are read at once: a 7z's block is decoded whole.
QByteArray sumIn(const Place &place, const QString &name, const QSet<quint32> &withSums) {
    // As much as a Neo Geo's biggest file by far, and a 7z's block as
    // makeCopy() takes it.
    constexpr qint64 kMostBytes = qint64(256) * 1024 * 1024;
    constexpr qint64 kMostBlockBytes = qint64(1536) * 1024 * 1024;
    if (!place.sums) {
        QStringList names;
        for (const auto &[file, crc] : place.files) {
            if (withSums.contains(crc) && !place.withoutCrc.contains(file))
                names << file;
        }
        QHash<QString, QByteArray> sums;
        const auto take = [&sums](const QString &file, const QByteArray &data) { sums.insert(file, sha1Of(data)); };
        if (formatOf(place.path) == k7z)
            sevenzip::read(place.path, names, kMostBlockBytes, take);
        else
            zipfiles::read(place.path, names, kMostBytes, take);
        place.sums = sums;
    }
    return place.sums->value(name);
}

// A folder's file as it was read: its CRC-32 and SHA-1; nullopt for none.
using FolderFile = std::optional<std::pair<quint32, QByteArray>>;

// Whether file is in the places, as the program looks for it; "" when it
// is, else why not. A folder's file is read for its CRC-32 (folderFiles
// keeps what was read), and one with a SHA-1 for that too, as sumIn().
QString find(const File &file, const QList<Place> &places, const QString &parentArchives,
             const QSet<quint32> &withSums, QHash<QString, FolderFile> *folderFiles) {
    const QString altered = QStringLiteral("%1 has the CRC32 expected (%2) but other contents: it is the original "
                                           "game's, or of another version of the patch").arg(file.name, hex(file.crc));
    bool other = false;
    for (const Place &place : places) {
        if (place.folder)
            continue;
        for (const auto &[name, crc] : place.files) {
            const QString base = name.section(QLatin1Char('/'), -1);
            const bool byCrc = file.crc != 0 && !place.withoutCrc.contains(name);
            if (byCrc ? crc != file.crc : base != file.name)
                continue;
            if (!byCrc || file.sha1.isEmpty() || sumIn(place, name, withSums) == file.sha1)
                return QString();
            other = true;
        }
    }
    const auto folder = std::find_if(places.cbegin(), places.cend(), [](const Place &p) { return p.folder; });
    if (folder == places.cend())
        return other ? altered
                     : QStringLiteral("The set has no %1 (CRC32 %2): it may be in %3, which should be beside it")
                           .arg(file.name, hex(file.crc), parentArchives);
    const QString path = folder->path + QLatin1Char('/') + file.name;
    auto read = folderFiles->constFind(path);
    if (read == folderFiles->constEnd()) {
        QFile in(path);
        FolderFile made;
        if (in.open(QIODevice::ReadOnly)) {
            const QByteArray data = in.readAll();
            made = { crc32Of(data), file.sha1.isEmpty() ? QByteArray() : sha1Of(data) };
        }
        read = folderFiles->insert(path, made);
    }
    if (!read->has_value())
        return other ? altered : QStringLiteral("Missing file: %1").arg(file.name);
    const auto &[crc, sha1] = **read;
    if (file.crc && crc != file.crc)
        return QStringLiteral("%1 is not the file its program is made from (CRC32 %2, expected %3)")
            .arg(file.name, hex(crc), hex(file.crc));
    return file.sha1.isEmpty() || sha1 == file.sha1 ? QString() : altered;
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
        game.parents = o.value(QLatin1String("parent")).toString().split(QLatin1Char(' '), Qt::SkipEmptyParts);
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
                                 filesOf(x.value(QLatin1String("program"))), filesOf(x.value(QLatin1String("key"))),
                                 filesOf(x.value(QLatin1String("graphics"))) });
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
    QStringList names{ game.own.set };
    names << game.parents;
    for (const Variant &other : game.others)
        names << other.set;
    for (const QString &name : std::as_const(names)) {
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

QString formatOf(const QString &setPath) {
    if (QFileInfo(setPath).isDir())
        return kFolder;
    return setPath.endsWith(QLatin1String(".7z"), Qt::CaseInsensitive) ? k7z : kZip;
}

namespace {

// What a program needs a set as where it reads only formats.
QString needs(const QStringList &formats) {
    return formats.contains(kZip) ? QStringLiteral("needs a .zip")
         : formats.contains(k7z)  ? QStringLiteral("needs a .7z")
                                  : QStringLiteral("needs a folder of its files");
}

Verdict checkPlaces(const Game &game, const QString &set, const QString &setPath, const QList<Place> &places);

// The set checked as a program that reads formats (every kind for none)
// looks for its files: the set's own file of a kind it doesn't read is no
// set to it, an archive beside it of such a kind not looked in. The places
// read, for whoever asks (kept).
Verdict checkAs(const Game &game, const QString &set, const QString &setPath, const QStringList &formats,
                QList<Place> *kept = nullptr) {
    Verdict verdict;
    const auto reads = [&formats](const QString &kind) { return formats.isEmpty() || formats.contains(kind); };
    if (!reads(formatOf(setPath))) {
        verdict.problem = needs(formats);
        return verdict;
    }
    QList<Place> places;
    const QStringList paths = placesOf(game, setPath);
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const QFileInfo info(paths.at(i));
        if (!info.exists())
            continue;
        if (i > 0 && (!isArchive(paths.at(i)) || !reads(formatOf(paths.at(i)))))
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
    if (kept)
        *kept = places;
    return checkPlaces(game, set, setPath, places);
}

// The set checked in those places alone.
Verdict checkPlaces(const Game &game, const QString &set, const QString &setPath, const QList<Place> &places) {
    Verdict verdict;
    if (places.isEmpty()) {
        verdict.problem = QStringLiteral("There is no %1").arg(setPath);
        return verdict;
    }
    QStringList archives;
    for (const QString &parent : game.parents.isEmpty() ? QStringList{ game.own.set } : game.parents)
        archives << parent + QStringLiteral(".zip");
    const QString parentArchives = archives.join(QStringLiteral(" or "));
    QHash<QString, FolderFile> folderFiles;
    QSet<quint32> withSums;
    for (const QList<File> *list : { &game.own.program, &game.graphics, &game.soundProgram, &game.samples }) {
        for (const File &file : *list) {
            if (!file.sha1.isEmpty())
                withSums.insert(file.crc);
        }
    }
    // The program, its key and its graphics (the game's, for a variant
    // without its own): the variant the set is named for first, then the
    // game's own, then any other whose files are all there.
    const auto programOf = [&](const Variant &variant) {
        for (const File &file : variant.program) {
            const QString why = find(file, places, parentArchives, withSums, &folderFiles);
            if (!why.isEmpty())
                return why;
        }
        // Its key, where the board has one (a CPS-2's; scripts/make-recomp-
        // sets.py lists none for a CPS-1 and refuses a CPS-2 game without).
        if (!variant.key.isEmpty()) {
            const QString why = find(variant.key.first(), places, parentArchives, withSums, &folderFiles);
            if (!why.isEmpty())
                return why;
        }
        for (const File &file : variant.graphics.isEmpty() ? game.graphics : variant.graphics) {
            const QString why = find(file, places, parentArchives, withSums, &folderFiles);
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
    for (const QList<File> *list : { &game.soundProgram, &game.samples }) {
        for (const File &file : *list) {
            const QString why = find(file, places, parentArchives, withSums, &folderFiles);
            if (!why.isEmpty()) {
                verdict.problem = why;
                return verdict;
            }
        }
    }
    verdict.ok = true;
    return verdict;
}

} // namespace

Verdict checkSet(const Game &game, const QString &set, const QString &setPath, const QStringList &formats) {
    // As OSD/OS reads it: every kind.
    Verdict verdict = checkAs(game, set, setPath, {});
    verdict.stamps = stampsOf(game, setPath);
    if (!verdict.ok || formats.isEmpty())
        return verdict;
    // As its programs read it, where one of its places is of a kind they
    // don't.
    const QStringList paths = placesOf(game, setPath);
    const bool unread = std::any_of(paths.cbegin(), paths.cend(), [&](const QString &path) {
        const bool own = path == paths.first();
        return (own || isArchive(path)) && QFileInfo::exists(path) && !formats.contains(formatOf(path));
    });
    if (!unread || checkAs(game, set, setPath, formats).ok)
        return verdict;
    if (formats.contains(kFolder)) {
        verdict.copy = true;
    } else {
        verdict.ok = false;
        verdict.problem = needs(formats);
    }
    return verdict;
}

QStringList archivesOf(const Game &game, const QString &set, const QString &setPath, const QStringList &formats) {
    if (formatOf(setPath) == kFolder)
        return {};
    // Those its programs read, where they do; else every kind's, which it
    // plays a copy of.
    QList<Place> places;
    if ((formats.isEmpty() || !checkAs(game, set, setPath, formats, &places).ok)
        && !checkAs(game, set, setPath, {}, &places).ok)
        return {};
    // Each one beside it that the set passes its check without, left out.
    for (qsizetype i = places.size() - 1; i > 0; --i) {
        const Place place = places.takeAt(i);
        if (!checkPlaces(game, set, setPath, places).ok)
            places.insert(i, place);
    }
    QStringList paths;
    for (const Place &place : std::as_const(places))
        paths << place.path;
    return paths;
}

QString copiesFolder(const Project &project, const QString &dataRoot) {
    return installFolder(project, dataRoot) + QStringLiteral("/sets");
}

QString copyPath(const Project &project, const QString &dataRoot, const QString &set) {
    return copiesFolder(project, dataRoot) + QLatin1Char('/') + set;
}

namespace {

const QLatin1String kSourceEnding(".source");

QByteArray stampsJson(const QHash<QString, QString> &stamps) {
    QJsonObject o;
    for (auto it = stamps.constBegin(); it != stamps.constEnd(); ++it)
        o.insert(it.key(), it.value());
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

// An archive's files as its table gives them: name, CRC-32, whether it
// gives one. Empty for one that can't be read.
struct Listed {
    QString name;
    quint32 crc = 0;
    bool hasCrc = true;
};
QList<Listed> listed(const QString &path) {
    QList<Listed> files;
    if (formatOf(path) == k7z) {
        for (const sevenzip::Entry &e : sevenzip::entries(path))
            files.append({ e.name, e.crc, e.hasCrc || e.size == 0 });
    } else {
        for (const zipfiles::Entry &e : zipfiles::entries(path))
            files.append({ e.name, e.crc, true });
    }
    return files;
}

} // namespace

bool copyIsCurrent(const Game &game, const QString &setPath, const QString &copy) {
    if (!QFileInfo(copy).isDir())
        return false;
    QJsonObject json;
    if (!filetext::readJsonObject(copy + kSourceEnding, &json))
        return false;
    QHash<QString, QString> made;
    for (auto it = json.constBegin(); it != json.constEnd(); ++it)
        made.insert(it.key(), it.value().toString());
    return made == stampsOf(game, setPath);
}

QString makeCopy(const Game &game, const QString &set, const QString &setPath, const QString &copy) {
    // What it is made from, as it is before anything of it is read: a
    // place changed meanwhile has the copy made again.
    const QHash<QString, QString> stamps = stampsOf(game, setPath);
    const QFileInfo target(copy);
    const QString part = target.absolutePath() + QStringLiteral("/.") + target.fileName() + QStringLiteral(".part");
    QDir(part).removeRecursively();
    if (!QDir().mkpath(part))
        return QStringLiteral("%1 could not be made").arg(part);
    const auto fail = [&part](const QString &why) {
        QDir(part).removeRecursively();
        return why;
    };
    // The files its program may read, each once: a name of the list's own,
    // never a path. Those of a variant the set doesn't hold are left out
    // below, as the check passes them by.
    QList<File> needed;
    QSet<std::pair<QString, quint32>> listedOnce;
    const auto add = [&](const QList<File> &files) {
        for (const File &file : files) {
            if (!listedOnce.contains({ file.name, file.crc })) {
                listedOnce.insert({ file.name, file.crc });
                needed.append(file);
            }
        }
    };
    add(game.own.program);
    add(game.own.key);
    for (const Variant &other : game.others) {
        add(other.program);
        add(other.key);
        add(other.graphics);
    }
    add(game.graphics);
    add(game.soundProgram);
    add(game.samples);
    for (const File &file : std::as_const(needed)) {
        if (sevenzip::safeRelativePath(file.name) != file.name || file.name.contains(QLatin1Char('/')))
            return fail(QStringLiteral("%1 is not a file's name").arg(file.name));
    }
    QSet<QString> placed;
    const QStringList paths = placesOf(game, setPath);
    int unpacked = 0;
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const QString &path = paths.at(i);
        const QFileInfo info(path);
        if (!info.exists() || (i > 0 && !isArchive(path)))
            continue;
        if (info.isDir()) {
            // A folder's files by their names, as the check reads them.
            for (const File &file : std::as_const(needed)) {
                const QString from = path + QLatin1Char('/') + file.name;
                if (placed.contains(file.name) || !QFileInfo(from).isFile())
                    continue;
                if (!QFile::copy(from, part + QLatin1Char('/') + file.name))
                    return fail(QStringLiteral("%1 could not be copied").arg(from));
                placed.insert(file.name);
            }
            continue;
        }
        // An archive's by their CRC-32 (by name where its table gives none),
        // as the check finds them: only one with a file still wanted is
        // unpacked, aside, and what is wanted of it taken.
        QList<std::pair<File, QString>> here;
        const QList<Listed> files = listed(path);
        for (const File &file : std::as_const(needed)) {
            if (placed.contains(file.name))
                continue;
            for (const Listed &entry : files) {
                if (sevenzip::safeRelativePath(entry.name).isEmpty())
                    continue;
                const bool byCrc = file.crc != 0 && entry.hasCrc;
                if (byCrc ? entry.crc == file.crc : entry.name.section(QLatin1Char('/'), -1) == file.name) {
                    here.append({ file, entry.name });
                    break;
                }
            }
        }
        if (here.isEmpty())
            continue;
        const QString aside = part + QStringLiteral("/.unpacked-") + QString::number(unpacked++);
        // As much as an install of the programs may unpack (ProgramInstaller):
        // far more than any set the catalogs list.
        constexpr qint64 kMostBytes = qint64(3) * 1024 * 1024 * 1024;
        constexpr qint64 kMostBlockBytes = qint64(1536) * 1024 * 1024;
        const QString why = formatOf(path) == k7z ? sevenzip::extract(path, aside, kMostBytes, kMostBlockBytes)
                                                  : zipfiles::extract(path, aside, kMostBytes);
        if (!why.isEmpty())
            return fail(QStringLiteral("%1: %2").arg(info.fileName(), why));
        // An entry two of its files are (the same bytes under two names)
        // moved once and copied after.
        QHash<QString, QString> taken;
        for (const auto &[file, entry] : std::as_const(here)) {
            const QString to = part + QLatin1Char('/') + file.name;
            const auto first = taken.constFind(entry);
            const bool ok = first != taken.constEnd()
                                ? QFile::copy(*first, to)
                                : QFile::rename(aside + QLatin1Char('/') + sevenzip::safeRelativePath(entry), to);
            if (!ok)
                return fail(QStringLiteral("%1 of %2 could not be taken").arg(entry, info.fileName()));
            taken.insert(entry, to);
            placed.insert(file.name);
        }
        QDir(aside).removeRecursively();
    }
    // The copy checked as its program reads it, a folder with nothing beside.
    const Verdict made = checkAs(game, set, part, { kFolder });
    if (!made.ok)
        return fail(made.problem);
    // In place whole: the copy before it, and what said it was made, gone
    // first; what it is made from written last, as what says it is whole.
    QFile::remove(copy + kSourceEnding);
    QDir(copy).removeRecursively();
    if (!QDir().rename(part, copy))
        return fail(QStringLiteral("%1 could not be put in place").arg(copy));
    QSaveFile source(copy + kSourceEnding);
    if (!source.open(QIODevice::WriteOnly) || source.write(stampsJson(stamps)) < 0 || !source.commit())
        return QStringLiteral("%1 could not be written").arg(source.fileName());
    return QString();
}

void dropCopies(const QString &folder, const QSet<QString> &keep) {
    const QDir dir(folder);
    for (const QFileInfo &entry : dir.entryInfoList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot)) {
        const QString name = entry.fileName();
        const QString set = name.endsWith(kSourceEnding) ? name.chopped(kSourceEnding.size()) : name;
        // A copy cut short (".<set>.part"), and one no set needs.
        if (!name.startsWith(QLatin1Char('.')) && keep.contains(set))
            continue;
        if (entry.isDir() && !entry.isSymLink())
            QDir(entry.absoluteFilePath()).removeRecursively();
        else
            QFile::remove(entry.absoluteFilePath());
    }
}

} // namespace recomp
