#include "PlaylistsBackend.h"

#include "../../AppCore.h"
#include "../../util/AsyncDirectoryCache.h"
#include "../../util/AtomicFile.h"
#include "../../util/ChildEnvironment.h"
#include "../../util/FileNames.h"
#include "../../util/FileText.h"
#include "../../util/RowList.h"
#include "../../util/DurableFile.h"
#include "../../util/YtDlpError.h"
#include "../../util/YtDlpLocator.h"
#include "../local_files/LocalFilesBackend.h"
#include "../youtube/YouTubeBackend.h"
#include "MediaServer.h"
#include "ServerDownload.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <memory>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

const QString kModuleId = QStringLiteral("com.osdos.playlists");
const QString kLocalFiles = QStringLiteral("com.osdos.local_files");
const QString kYouTube = QStringLiteral("com.osdos.youtube");
// A server's folder that could not be listed is asked for again this long
// after.
constexpr qint64 kListingRetryMs = 15000;
// A download that failed in a way that may pass by itself (no network yet
// after a power cut, Wi-Fi gone mid-transfer, a server still starting) is
// tried again this long after, twice as long each time it fails again and an
// hour at most, and from the start again once a download succeeds.
constexpr int kRetryFirstMs = 60 * 1000;
constexpr int kRetryMostMs = 60 * 60 * 1000;
// What a cancelled download left is removed once its yt-dlp has ended, and
// once more this long after, for a file the ffmpeg under it let go of last.
constexpr int kRemoveAgainMs = 1500;
// How often the room left is looked at while yt-dlp runs, whatever it says
// of its progress (none while ffmpeg puts the file together).
constexpr int kRoomCheckMs = 2000;

#ifdef Q_OS_WIN
// The job object a download's yt-dlp runs in (keepInJob()), on its QProcess.
constexpr char kJobProperty[] = "osdosDownloadJob";

// yt-dlp, and all it starts, in a job object of their own, which ends them
// together (TerminateJobObject(), signalDownload()) and with the last handle
// of it, closed as the QProcess goes (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE).
// Windows has no process group: a kill of yt-dlp alone left the ffmpeg it
// runs writing on, and yt-dlp.exe, a packed Python, runs its Python as a
// process of its own under it. Put in as soon as it has started, before it
// has started anything: it unpacks itself and asks YouTube first.
void keepInJob(QProcess *process) {
    const DWORD pid = DWORD(process->processId());
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (!job) {
        qWarning("[Playlists] no job object for yt-dlp (error %lu): a cancel ends it alone",
                 static_cast<unsigned long>(GetLastError()));
        return;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, pid);
    const bool kept = handle
                      && SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, DWORD(sizeof(limits)))
                      && AssignProcessToJobObject(job, handle);
    const DWORD error = kept ? 0 : GetLastError();
    if (handle)
        CloseHandle(handle);
    if (!kept) {
        qWarning("[Playlists] yt-dlp couldn't be put in a job object (error %lu): a cancel ends it alone",
                 static_cast<unsigned long>(error));
        CloseHandle(job);
        return;
    }
    process->setProperty(kJobProperty, QVariant::fromValue(reinterpret_cast<quintptr>(job)));
    QObject::connect(process, &QObject::destroyed, [job]() { CloseHandle(job); });
}

HANDLE jobOf(const QProcess *process) {
    return reinterpret_cast<HANDLE>(process->property(kJobProperty).value<quintptr>());
}
#endif

// To yt-dlp and the ffmpeg under it, by their group, or on Windows by their
// job (keepInJob()): killed alone, yt-dlp would leave ffmpeg writing on. An
// interrupt lets yt-dlp tidy up; the kill ends what ignored it. Windows has
// no interrupt to send a program without a console: the job ends at once.
void signalDownload(QProcess *process, bool kill) {
#ifdef Q_OS_UNIX
    if (process->processId() > 0) {
        ::killpg(pid_t(process->processId()), kill ? SIGKILL : SIGINT);
        return;
    }
#elif defined(Q_OS_WIN)
    Q_UNUSED(kill)
    if (const HANDLE job = jobOf(process); job && TerminateJobObject(job, 1))
        return;
#else
    Q_UNUSED(kill)
#endif
    process->kill();
}

// Ends yt-dlp: an interrupt first, for it to tidy up, and the kill a moment
// later if it hasn't gone; the app's thread never waits on it.
void endDownload(QProcess *process) {
    signalDownload(process, false);
    QTimer::singleShot(2000, process, [process]() {
        if (process->state() != QProcess::NotRunning)
            signalDownload(process, true);
    });
}

// A size as yt-dlp writes it ("50.31", "MiB"), in bytes.
qint64 bytesOf(const QString &number, const QString &unit) {
    const int power = unit.size() == 3 ? int(QStringLiteral("KMGT").indexOf(unit.at(0))) + 1 : 0;
    return qint64(number.toDouble() * double(qint64(1) << (10 * power)));
}

// The prefix of an item's key, by module: a server's is its id's last part
// ("jellyfin:", "emby:").
QString keyPrefix(const QString &moduleId) {
    if (moduleId == kLocalFiles) return QStringLiteral("local:");
    if (moduleId == kYouTube) return QStringLiteral("youtube:");
    return moduleId.section(QLatin1Char('.'), -1) + QLatin1Char(':');
}

// The folder a module's downloads go in, under the download folder.
QString sourceFolderName(const QString &moduleId) {
    if (moduleId == kYouTube) return QStringLiteral("YouTube");
    QString name = moduleId.section(QLatin1Char('.'), -1);
    name[0] = name[0].toUpper();
    return name;
}

// A file's data flushed to the card, then its folder's entry for it: the film
// partition is exFAT, which a power cut mid-write can leave half done. Slow
// on a card (seconds for a film), so never on the app's thread.
void syncFolder(const QString &folder) {
    const QString error = syncPath(folder, true);
    if (!error.isEmpty()) qWarning("[Playlists] folder sync failed: %s", qPrintable(error));
}

// A YouTube video's id, from whichever of its fields an entry has.
QString youtubeId(const QVariantMap &entry) {
    QString id = entry.value(QStringLiteral("videoId")).toString();
    if (!id.isEmpty())
        return id;
    static const QRegularExpression kFromUrl(QStringLiteral("[?&]v=([A-Za-z0-9_-]{6,})"));
    const QRegularExpressionMatch m = kFromUrl.match(entry.value(QStringLiteral("url")).toString());
    if (m.hasMatch())
        return m.captured(1);
    const QString path = entry.value(QStringLiteral("path")).toString();
    if (path.startsWith(QLatin1String("video/")))
        return path.mid(6);
    return {};
}

} // namespace

PlaylistsBackend::PlaylistsBackend(const QString &dataRoot, AppCore *appCore, LocalFilesBackend *localFiles,
                                   YouTubeBackend *youtube, const QHash<QString, MediaServer *> &servers,
                                   QObject *parent)
    : QObject(parent), m_dataRoot(dataRoot), m_appCore(appCore), m_localFiles(localFiles),
      m_youtube(youtube), m_servers(servers), m_lookTimer(new QTimer(this)),
      m_looks(new AsyncDirectoryCache(this)), m_retryTimer(new QTimer(this)), m_retryMs(kRetryFirstMs) {
    // Once a page has asked about all of its files.
    m_lookTimer->setSingleShot(true);
    connect(m_lookTimer, &QTimer::timeout, this, &PlaylistsBackend::lookAtFiles);
    m_looks->ready = [this](const QString &folder) { filesLookedAt(folder); };
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &PlaylistsBackend::retryFailed);
    load();
    // What was left to download goes on once the app has settled (and the
    // network, at boot, has had a chance to come up), and only with the
    // module on: off, it downloads nothing until it is turned on again.
    if (moduleEnabled())
        QTimer::singleShot(15000, this, &PlaylistsBackend::queueOfflineItems);
}

PlaylistsBackend::~PlaylistsBackend() {
    // A download cut short is begun again next time, and carries on from its
    // part file, which stays.
    if (QProcess *process = m_active.process) {
        process->disconnect(this);
        signalDownload(process, false);
        if (!process->waitForFinished(2000)) {
            signalDownload(process, true);
            process->waitForFinished(500);
        }
    }
    if (m_active.download)
        m_active.download->cancel();
}

// ---------------------------------------------------------------------------
// Storage
// ---------------------------------------------------------------------------

void PlaylistsBackend::load() {
    const QString path = m_dataRoot + QStringLiteral("/playlists.json");
    QJsonObject root;
    QString why;
    if (!filetext::readJsonObject(path, &root, &why)) {
        // One that is there but isn't JSON (a stray comma from editing it by
        // hand) is kept aside, in place of one kept before: the next save
        // would write over every playlist in it.
        if (!why.isEmpty()) {
            const QString aside = path + QStringLiteral(".damaged");
            QFile::remove(aside);
            if (QFile::rename(path, aside))
                qWarning("[Playlists] playlists.json can't be read (%s): kept as playlists.json.damaged", qPrintable(why));
            else
                qWarning("[Playlists] playlists.json can't be read (%s), nor kept aside", qPrintable(why));
        }
        return;
    }
    for (const QJsonValue &v : root.value(QStringLiteral("playlists")).toArray())
        m_playlists << v.toObject();
    const QJsonObject downloads = root.value(QStringLiteral("downloads")).toObject();
    for (auto it = downloads.begin(); it != downloads.end(); ++it)
        m_downloads.insert(it.key(), it.value().toObject());
}

void PlaylistsBackend::save() const {
    QJsonArray playlists;
    for (const QJsonObject &p : m_playlists)
        playlists << p;
    QJsonObject downloads;
    for (auto it = m_downloads.begin(); it != m_downloads.end(); ++it)
        downloads.insert(it.key(), it.value());
    QJsonObject root;
    root.insert(QStringLiteral("playlists"), playlists);
    root.insert(QStringLiteral("downloads"), downloads);
    QDir().mkpath(m_dataRoot);
    // Atomically, as every state file: a card that fills mid-write would
    // otherwise leave a cut-short file, read as no playlists at all.
    writeFileAtomically(m_dataRoot + QStringLiteral("/playlists.json"), QJsonDocument(root).toJson());
}

int PlaylistsBackend::indexOf(const QString &id) const {
    for (int i = 0; i < m_playlists.size(); ++i)
        if (m_playlists[i].value(QStringLiteral("id")).toString() == id)
            return i;
    return -1;
}

QJsonObject PlaylistsBackend::itemByKey(const QString &key) const {
    for (const QJsonObject &p : m_playlists)
        for (const QJsonValue &v : p.value(QStringLiteral("items")).toArray())
            if (v.toObject().value(QStringLiteral("key")).toString() == key)
                return v.toObject();
    return {};
}

QString PlaylistsBackend::downloadFolder() const {
    const QString chosen = m_appCore
        ? m_appCore->get_setting(kModuleId, QStringLiteral("download_folder")).toString().trimmed()
        : QString();
    if (!chosen.isEmpty())
        return chosen;
    const QString media = m_localFiles ? m_localFiles->mediaRoot() : m_dataRoot + QStringLiteral("/media");
    return QDir(media).filePath(QStringLiteral("Playlists"));
}

QString PlaylistsBackend::sourceFolder(const QString &name) const {
    const QString folder = QDir(downloadFolder()).filePath(name);
    QDir().mkpath(folder);
    return folder;
}

bool PlaylistsBackend::moduleEnabled() const {
    return !m_appCore || m_appCore->is_module_enabled(kModuleId);
}

void PlaylistsBackend::onSettingChanged(const QString &moduleId, const QString &key,
                                        const QVariant &value) {
    Q_UNUSED(value)
    if (moduleId != kModuleId)
        return;
    // Downloads made so far stay where they are; what comes next goes to the
    // folder now chosen.
    if (key == QLatin1String("download_folder")) {
        emit playlistsChanged();
    } else if (key == QLatin1String("enabled")) {
        if (moduleEnabled()) {
            queueOfflineItems();
            // What waited in the queue while it was off goes on too.
            QTimer::singleShot(0, this, &PlaylistsBackend::startNext);
        } else {
            pauseDownloads();
        }
    }
}

// ---------------------------------------------------------------------------
// Lists
// ---------------------------------------------------------------------------

QVariantList PlaylistsBackend::playlists() const {
    QVariantList out;
    for (const QJsonObject &p : m_playlists) {
        const QString kind = p.value(QStringLiteral("kind")).toString();
        const QJsonArray items = p.value(QStringLiteral("items")).toArray();
        int ready = 0;
        for (const QJsonValue &v : items) {
            int percent = 0;
            QString reason;
            if (itemState(v.toObject(), kind, &percent, &reason) == QLatin1String("ready"))
                ++ready;
        }
        out << QVariantMap{{QStringLiteral("id"), p.value(QStringLiteral("id")).toString()},
                           {QStringLiteral("name"), p.value(QStringLiteral("name")).toString()},
                           {QStringLiteral("kind"), kind},
                           {QStringLiteral("order"), p.value(QStringLiteral("order")).toString()},
                           {QStringLiteral("count"), int(items.size())},
                           {QStringLiteral("ready"), ready}};
    }
    return out;
}

QVariantMap PlaylistsBackend::playlist(const QString &id) const {
    const int i = indexOf(id);
    if (i < 0)
        return {};
    const QJsonObject p = m_playlists[i];
    const QString kind = p.value(QStringLiteral("kind")).toString();
    QVariantList items;
    for (const QJsonValue &v : p.value(QStringLiteral("items")).toArray()) {
        const QJsonObject item = v.toObject();
        int percent = 0;
        QString reason;
        const QString state = itemState(item, kind, &percent, &reason);
        items << QVariantMap{{QStringLiteral("id"), item.value(QStringLiteral("id")).toString()},
                             {QStringLiteral("module"), item.value(QStringLiteral("module")).toString()},
                             {QStringLiteral("key"), item.value(QStringLiteral("key")).toString()},
                             {QStringLiteral("title"), item.value(QStringLiteral("title")).toString()},
                             {QStringLiteral("source"), item.value(QStringLiteral("source")).toObject().toVariantMap()},
                             {QStringLiteral("state"), state},
                             {QStringLiteral("percent"), percent},
                             {QStringLiteral("reason"), reason}};
    }
    return {{QStringLiteral("id"), id},
            {QStringLiteral("name"), p.value(QStringLiteral("name")).toString()},
            {QStringLiteral("kind"), kind},
            {QStringLiteral("order"), p.value(QStringLiteral("order")).toString()},
            {QStringLiteral("items"), items}};
}

QString PlaylistsBackend::createPlaylist(const QString &name, const QString &kind) {
    QJsonObject p;
    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    p.insert(QStringLiteral("id"), id);
    p.insert(QStringLiteral("name"), name.trimmed().isEmpty() ? QStringLiteral("Playlist") : name.trimmed());
    p.insert(QStringLiteral("kind"), kind == QLatin1String("offline") ? QStringLiteral("offline")
                                                                     : QStringLiteral("online"));
    p.insert(QStringLiteral("order"), QStringLiteral("inorder"));
    p.insert(QStringLiteral("items"), QJsonArray());
    m_playlists << p;
    save();
    emit playlistsChanged();
    return id;
}

void PlaylistsBackend::renamePlaylist(const QString &id, const QString &name) {
    const int i = indexOf(id);
    if (i < 0 || name.trimmed().isEmpty())
        return;
    m_playlists[i].insert(QStringLiteral("name"), name.trimmed());
    save();
    emit playlistsChanged();
}

void PlaylistsBackend::deletePlaylist(const QString &id) {
    const int i = indexOf(id);
    if (i < 0)
        return;
    m_playlists.removeAt(i);
    m_prepared.remove(id);
    removeM3us(id);
    dropUnreferenced();
    save();
    emit playlistsChanged();
}

void PlaylistsBackend::setOrder(const QString &id, const QString &order) {
    const int i = indexOf(id);
    if (i < 0)
        return;
    m_playlists[i].insert(QStringLiteral("order"), order == QLatin1String("shuffle") ? QStringLiteral("shuffle")
                                                                                    : QStringLiteral("inorder"));
    save();
    emit playlistsChanged();
}

bool PlaylistsBackend::supports(const QString &moduleId) const {
    // Every source mpv plays here can also be put on the device: Local Files'
    // files are on it already, the others download.
    return moduleId == kLocalFiles || moduleId == kYouTube || m_servers.contains(moduleId);
}

QJsonObject PlaylistsBackend::itemFor(const QString &moduleId, const QVariantMap &entry) const {
    QJsonObject source;
    QString id;
    QString title = entry.value(QStringLiteral("title")).toString();
    if (title.isEmpty())
        title = entry.value(QStringLiteral("name")).toString();
    if (moduleId == kLocalFiles) {
        if (entry.value(QStringLiteral("isFolder")).toBool())
            return {};
        id = entry.value(QStringLiteral("path")).toString();
        // Not a playlist of Local Files' own (.m3u, .m3u8): mpv plays one in
        // the list's place as all the videos in it, so every place after it
        // would name another video than the one playing (savePosition).
        const QString suffix = QFileInfo(id).suffix().toLower();
        if (suffix == QLatin1String("m3u") || suffix == QLatin1String("m3u8"))
            return {};
        source.insert(QStringLiteral("path"), id);
        if (title.isEmpty())
            title = QFileInfo(id).completeBaseName();
    } else if (moduleId == kYouTube) {
        id = youtubeId(entry);
        source.insert(QStringLiteral("videoId"), id);
        source.insert(QStringLiteral("channel"), entry.value(QStringLiteral("channelName")).toString());
    } else if (m_servers.contains(moduleId)) {
        if (entry.value(QStringLiteral("isFolder")).toBool())
            return {};
        id = entry.value(QStringLiteral("itemId")).toString();
        source.insert(QStringLiteral("itemId"), id);
        // An episode: its show, to tell it from another show's "Pilot".
        const QString series = entry.value(QStringLiteral("grandparentTitle")).toString();
        if (entry.value(QStringLiteral("type")).toString() == QLatin1String("episode")
            && !series.isEmpty() && !title.startsWith(series))
            title = series + QStringLiteral(" - ") + title;
    }
    if (id.isEmpty())
        return {};
    QJsonObject item;
    item.insert(QStringLiteral("id"), QUuid::createUuid().toString(QUuid::WithoutBraces));
    item.insert(QStringLiteral("module"), moduleId);
    item.insert(QStringLiteral("key"), keyPrefix(moduleId) + id);
    item.insert(QStringLiteral("title"), title.isEmpty() ? id : title);
    item.insert(QStringLiteral("source"), source);
    return item;
}

QVariantMap PlaylistsBackend::addEntry(const QString &playlistId, const QString &moduleId,
                                       const QVariantMap &entry) {
    const int i = indexOf(playlistId);
    if (i < 0)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("reason"), QStringLiteral("unknown")}};
    const QJsonObject item = supports(moduleId) ? itemFor(moduleId, entry) : QJsonObject();
    if (item.isEmpty())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("reason"), QStringLiteral("unsupported")}};

    const QString title = item.value(QStringLiteral("title")).toString();
    QJsonArray items = m_playlists[i].value(QStringLiteral("items")).toArray();
    const QString key = item.value(QStringLiteral("key")).toString();
    for (const QJsonValue &v : items)
        if (v.toObject().value(QStringLiteral("key")).toString() == key)
            return {{QStringLiteral("ok"), false}, {QStringLiteral("reason"), QStringLiteral("duplicate")},
                    {QStringLiteral("title"), title}};
    items << item;
    m_playlists[i].insert(QStringLiteral("items"), items);
    save();
    const bool downloading = m_playlists[i].value(QStringLiteral("kind")).toString() == QLatin1String("offline")
                             && moduleId != kLocalFiles && enqueue(key);
    emit playlistsChanged();
    return {{QStringLiteral("ok"), true}, {QStringLiteral("title"), title},
            {QStringLiteral("downloading"), downloading}};
}

void PlaylistsBackend::removeItem(const QString &playlistId, const QString &itemId) {
    const int i = indexOf(playlistId);
    if (i < 0)
        return;
    QJsonArray items = m_playlists[i].value(QStringLiteral("items")).toArray();
    for (int j = 0; j < items.size(); ++j) {
        if (items[j].toObject().value(QStringLiteral("id")).toString() == itemId) {
            items.removeAt(j);
            break;
        }
    }
    m_playlists[i].insert(QStringLiteral("items"), items);
    dropUnreferenced();
    save();
    emit playlistsChanged();
}

void PlaylistsBackend::moveItem(const QString &playlistId, const QString &itemId, int delta) {
    const int i = indexOf(playlistId);
    if (i < 0)
        return;
    QJsonArray items = m_playlists[i].value(QStringLiteral("items")).toArray();
    for (int j = 0; j < items.size(); ++j) {
        if (items[j].toObject().value(QStringLiteral("id")).toString() != itemId)
            continue;
        const int to = j + delta;
        if (to < 0 || to >= items.size())
            return;
        const QJsonValue moved = items[j];
        items.removeAt(j);
        items.insert(to, moved);
        m_playlists[i].insert(QStringLiteral("items"), items);
        save();
        emit playlistsChanged();
        return;
    }
}

void PlaylistsBackend::retryDownloads(const QString &playlistId) {
    const int i = indexOf(playlistId);
    if (i < 0)
        return;
    for (const QJsonValue &v : m_playlists[i].value(QStringLiteral("items")).toArray()) {
        const QString key = v.toObject().value(QStringLiteral("key")).toString();
        if (m_downloads.value(key).value(QStringLiteral("state")).toString() == QLatin1String("failed"))
            m_downloads.remove(key);
    }
    save();
    queueOfflineItems();
    emit playlistsChanged();
}

// ---------------------------------------------------------------------------
// What plays
// ---------------------------------------------------------------------------

QString PlaylistsBackend::itemState(const QJsonObject &item, const QString &kind, int *percent,
                                    QString *reason) const {
    const QString module = item.value(QStringLiteral("module")).toString();
    const QJsonObject source = item.value(QStringLiteral("source")).toObject();
    if (module == kLocalFiles)
        return fileSeen(source.value(QStringLiteral("path")).toString()) == Presence::There
                   ? QStringLiteral("ready") : QStringLiteral("missing");
    if (kind != QLatin1String("offline")) {
        const MediaServer *server = m_servers.value(module);
        if (server && !server->signedIn()) {
            *reason = QStringLiteral("signed out");
            return QStringLiteral("missing");
        }
        return QStringLiteral("ready");
    }
    const QString key = item.value(QStringLiteral("key")).toString();
    if (m_active.key == key) {
        *percent = m_active.percent;
        return QStringLiteral("downloading");
    }
    if (const QString path = finishedPath(key); !path.isEmpty()) {
        const Presence file = fileSeen(path);
        if (file == Presence::There)
            return QStringLiteral("ready");
        if (file == Presence::Away) {
            *reason = QStringLiteral("its folder isn't there: ") + QFileInfo(path).absolutePath();
            return QStringLiteral("missing");
        }
    }
    const QJsonObject download = m_downloads.value(key);
    if (download.value(QStringLiteral("state")).toString() == QLatin1String("failed")) {
        *reason = download.value(QStringLiteral("reason")).toString();
        return QStringLiteral("failed");
    }
    return QStringLiteral("queued");
}

PlaylistsBackend::Presence PlaylistsBackend::presenceOf(const QString &path) {
    const QFileInfo file(path);
    return file.exists() ? Presence::There
           : QFileInfo::exists(file.absolutePath()) ? Presence::Gone : Presence::Away;
}

PlaylistsBackend::Presence PlaylistsBackend::fileNow(const QString &path) const {
    const Presence now = presenceOf(path);
    m_files.insert(path, now);
    return now;
}

PlaylistsBackend::Presence PlaylistsBackend::fileSeen(const QString &path) const {
    m_toLookAt[QFileInfo(path).absolutePath()].insert(path);
    m_lookTimer->start();
    return m_files.value(path, Presence::There);
}

// The files asked about, a folder at a time off the app's thread, so that a
// share that doesn't answer holds up its own files alone; a folder still
// being looked in is looked in again after that.
void PlaylistsBackend::lookAtFiles() {
    const QStringList folders = m_toLookAt.keys();
    for (const QString &folder : folders) {
        if (m_lookingIn.contains(folder))
            continue;
        m_lookingIn.insert(folder);
        m_looks->fetch(folder, [files = m_toLookAt.take(folder)]() {
            QVariantList found;
            for (const QString &path : files)
                found << QVariant(QVariantList{ path, int(presenceOf(path)) });
            return found;
        });
    }
}

void PlaylistsBackend::filesLookedAt(const QString &folder) {
    const QVariantList found = m_looks->fetch(folder, {}).toList();
    m_looks->forget(folder);
    m_lookingIn.remove(folder);
    bool differs = false;
    for (const QVariant &v : found) {
        const QString path = v.toList().value(0).toString();
        const auto now = Presence(v.toList().value(1).toInt());
        differs = differs || m_files.value(path, Presence::There) != now;
        m_files.insert(path, now);
    }
    if (m_toLookAt.contains(folder))
        m_lookTimer->start();
    if (differs)
        emit playlistsChanged();
}

QString PlaylistsBackend::playableUrl(const QJsonObject &item, const QString &kind) const {
    const QString module = item.value(QStringLiteral("module")).toString();
    const QJsonObject source = item.value(QStringLiteral("source")).toObject();
    if (module == kLocalFiles) {
        const QString path = source.value(QStringLiteral("path")).toString();
        return fileNow(path) == Presence::There ? path : QString();
    }
    if (kind == QLatin1String("offline"))
        return downloadedPath(item.value(QStringLiteral("key")).toString());
    if (module == kYouTube)
        return QStringLiteral("https://www.youtube.com/watch?v=") + source.value(QStringLiteral("videoId")).toString();
    const MediaServer *server = m_servers.value(module);
    return server && server->signedIn() ? server->streamUrl(source.value(QStringLiteral("itemId")).toString())
                                        : QString();
}

QVariantMap PlaylistsBackend::prepare(const QString &playlistId, const QString &fromItemId) {
    const int i = indexOf(playlistId);
    if (i < 0)
        return {};
    const QJsonObject p = m_playlists[i];
    const QString kind = p.value(QStringLiteral("kind")).toString();
    const bool shuffled = p.value(QStringLiteral("order")).toString() == QLatin1String("shuffle");
    struct Entry {
        QString id;
        QString title;
        QString url;
    };
    QList<Entry> entries;
    bool youtube = false;
    bool images = false;
    for (const QJsonValue &v : p.value(QStringLiteral("items")).toArray()) {
        const QJsonObject item = v.toObject();
        const QString url = playableUrl(item, kind);
        if (url.isEmpty())
            continue;
        const QString module = item.value(QStringLiteral("module")).toString();
        if (kind != QLatin1String("offline") && module == kYouTube)
            youtube = true;
        if (module == kLocalFiles && m_localFiles && m_localFiles->isImage(url))
            images = true;
        // The title mpv's display shows, on one line.
        entries << Entry{item.value(QStringLiteral("id")).toString(),
                         item.value(QStringLiteral("title")).toString().simplified(), url};
    }
    // Nothing to play, or not the video asked for: the last m3u stays, and
    // what is on it, as a session behind the menus may be playing from it.
    if (entries.isEmpty()
        || (!fromItemId.isEmpty() && std::none_of(entries.cbegin(), entries.cend(),
                                                  [&fromItemId](const Entry &e) { return e.id == fromItemId; })))
        return {{QStringLiteral("count"), int(entries.size())}, {QStringLiteral("startIndex"), -1}};
    // Shuffled here rather than by mpv, so the m3u's order is the order it
    // plays in and a place in it names a video (savePosition). The video it
    // is played from, if any, first.
    if (shuffled) {
        std::shuffle(entries.begin(), entries.end(), *QRandomGenerator::global());
        for (int j = 0; j < entries.size(); ++j) {
            if (entries[j].id == fromItemId) {
                entries.move(j, 0);
                break;
            }
        }
    }
    QStringList ids;
    QString m3u = QStringLiteral("#EXTM3U\n");
    for (const Entry &e : entries) {
        m3u += QStringLiteral("#EXTINF:-1,") + e.title + QLatin1Char('\n') + e.url + QLatin1Char('\n');
        ids << e.id;
    }
    // A new file each time: MpvController takes an identical command line for
    // the same session (one still playing behind the menus is carried on,
    // not started again), and a list played afresh is a new one. It may hold
    // a server's token: for this user's eyes only, and the last one only.
    const QString folder = m_dataRoot + QStringLiteral("/playlists");
    QDir().mkpath(folder);
    const QString name = playlistId + QLatin1Char('-') + QString::number(++m_serial) + QStringLiteral(".m3u");
    const QString path = folder + QLatin1Char('/') + name;
    // Owner-only from its first line, and whole or not at all: one that
    // can't be written (a full card) isn't played, and the one before stays
    // till one is.
    if (!writeFileAtomically(path, m3u.toUtf8(), QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return {{QStringLiteral("error"), QStringLiteral("The list could not be written in ") + folder}};
    removeM3us(playlistId, name);
    m_prepared.insert(playlistId, ids);

    // Where it stopped, for a list in order played from its start.
    const QJsonObject resume = p.value(QStringLiteral("resume")).toObject();
    const int resumeIndex = shuffled || !fromItemId.isEmpty()
                                ? -1 : int(ids.indexOf(resume.value(QStringLiteral("itemId")).toString()));
    return {{QStringLiteral("file"), path},
            {QStringLiteral("count"), int(ids.size())},
            {QStringLiteral("youtube"), youtube},
            {QStringLiteral("images"), images},
            {QStringLiteral("startIndex"), fromItemId.isEmpty() ? -1 : int(ids.indexOf(fromItemId))},
            {QStringLiteral("resumeIndex"), resumeIndex},
            {QStringLiteral("resumeMs"), resumeIndex >= 0 ? resume.value(QStringLiteral("positionMs")).toInt() : 0}};
}

void PlaylistsBackend::removeM3us(const QString &playlistId, const QString &keep) const {
    QDir folder(m_dataRoot + QStringLiteral("/playlists"));
    for (const QString &name : folder.entryList({playlistId + QStringLiteral("*.m3u")}, QDir::Files)) {
        if (name != keep)
            folder.remove(name);
    }
}

int PlaylistsBackend::savedPositionMs(const QString &playlistId) const {
    const int i = indexOf(playlistId);
    if (i < 0)
        return 0;
    return m_playlists[i].value(QStringLiteral("resume")).toObject().value(QStringLiteral("positionMs")).toInt();
}

void PlaylistsBackend::savePosition(const QString &playlistId, int index, int positionMs) {
    const int i = indexOf(playlistId);
    const QStringList ids = m_prepared.value(playlistId);
    if (i < 0 || index < 0 || index >= ids.size())
        return;
    m_playlists[i].insert(QStringLiteral("resume"),
                          QJsonObject{{QStringLiteral("itemId"), ids[index]},
                                      {QStringLiteral("positionMs"), positionMs}});
    save();
}

void PlaylistsBackend::clearPosition(const QString &playlistId) {
    const int i = indexOf(playlistId);
    if (i < 0 || !m_playlists[i].contains(QStringLiteral("resume")))
        return;
    m_playlists[i].remove(QStringLiteral("resume"));
    save();
}

// ---------------------------------------------------------------------------
// The servers' folders
// ---------------------------------------------------------------------------

namespace {
// What the tree calls a server's item. Episodes in a season come with their
// numbers; what is being watched, and next, with their shows, as the
// servers' own views have them.
QString serverItemName(const QVariantMap &item, bool numbered) {
    const QString title = item.value(QStringLiteral("title")).toString();
    if (item.value(QStringLiteral("type")).toString() != QLatin1String("episode"))
        return title;
    const int index = item.value(QStringLiteral("index")).toInt();
    if (numbered && index > 0)
        return QString::number(index) + QStringLiteral(". ") + title;
    const QString show = item.value(QStringLiteral("grandparentTitle")).toString();
    return show.isEmpty() ? title : show + QStringLiteral(" - ") + title;
}
QString serverItemPath(const QVariantMap &item, const QString &under) {
    return under + (item.value(QStringLiteral("isFolder")).toBool() ? QStringLiteral(":") : QStringLiteral(":item:"))
           + item.value(QStringLiteral("itemId")).toString();
}
} // namespace

QVariant PlaylistsBackend::serverRows(const QVariantList &items, const QString &moduleId, const QString &parentId,
                                      const QString &under) {
    const bool numbered = parentId != QLatin1String("resume") && parentId != QLatin1String("nextup");
    const auto row = [items, moduleId, under, numbered](int i) {
        const QVariantMap item = items.at(i).toMap();
        const bool folder = item.value(QStringLiteral("isFolder")).toBool();
        QVariantMap row{ { QStringLiteral("name"), serverItemName(item, numbered) },
                         { QStringLiteral("path"), serverItemPath(item, under) },
                         { QStringLiteral("isFolder"), folder } };
        if (!folder) {
            row.insert(QStringLiteral("kind"), QStringLiteral("video"));
            row.insert(QStringLiteral("module"), moduleId);
            row.insert(QStringLiteral("entry"), item);
        }
        return row;
    };
    const auto value = [items, under, numbered](int i, const QString &key) -> QVariant {
        const QVariantMap item = items.at(i).toMap();
        return key == QLatin1String("name") ? serverItemName(item, numbered)
               : key == QLatin1String("path") ? serverItemPath(item, under) : item.value(key);
    };
    return RowList::made(int(items.size()), row,
                         { QStringLiteral("name"), QStringLiteral("path"), QStringLiteral("isFolder") }, value);
}

QVariant PlaylistsBackend::serverListing(const QString &moduleId, const QString &parentId, const QString &under,
                                         bool preview) {
    const QString key = moduleId + QLatin1Char('|') + parentId;
    const auto cached = m_listings.constFind(key);
    if (cached != m_listings.constEnd())
        return serverRows(*cached, moduleId, parentId, under);
    MediaServer *server = m_servers.value(moduleId);
    if (!server || !server->signedIn())
        return QVariantList();
    // Refused a moment ago: empty for now, asked again after a while, so the
    // tree neither keeps the failure for the whole visit nor asks on and on.
    if (QDateTime::currentMSecsSinceEpoch() - m_listingsFailedAt.value(key, 0) < kListingRetryMs)
        return QVariantList();
    if (preview || m_listingsPending.contains(key))
        return QVariant();
    m_listingsPending.insert(key);
    m_listingsFailedAt.remove(key);
    const int epoch = m_listingsEpoch;
    server->browse(parentId, this, [this, key, moduleId, parentId, epoch](bool ok, const QVariantList &items) {
        // Asked for again since (forgetListings): this answer is not wanted.
        if (epoch != m_listingsEpoch)
            return;
        m_listingsPending.remove(key);
        if (!ok) {
            qWarning("[Playlists] %s listing %s failed", qPrintable(moduleId), qPrintable(parentId));
            m_listingsFailedAt.insert(key, QDateTime::currentMSecsSinceEpoch());
            emit serverListingReady(moduleId, parentId);
            return;
        }
        m_listings.insert(key, items);
        emit serverListingReady(moduleId, parentId);
    });
    return QVariant();
}

bool PlaylistsBackend::serverListingFailed(const QString &moduleId, const QString &parentId) const {
    return m_listingsFailedAt.contains(moduleId + QLatin1Char('|') + parentId);
}

void PlaylistsBackend::forgetListings() {
    m_listings.clear();
    m_listingsPending.clear();
    m_listingsFailedAt.clear();
    ++m_listingsEpoch;
}

// ---------------------------------------------------------------------------
// Downloads
// ---------------------------------------------------------------------------

QString PlaylistsBackend::finishedPath(const QString &key) const {
    const QJsonObject download = m_downloads.value(key);
    return download.value(QStringLiteral("state")).toString() == QLatin1String("done")
               ? download.value(QStringLiteral("path")).toString() : QString();
}

QString PlaylistsBackend::downloadedPath(const QString &key) const {
    const QString path = finishedPath(key);
    return !path.isEmpty() && fileNow(path) == Presence::There ? path : QString();
}

bool PlaylistsBackend::downloadAway(const QString &key) const {
    const QString path = finishedPath(key);
    return !path.isEmpty() && fileNow(path) == Presence::Away;
}

QList<QJsonObject> PlaylistsBackend::offlineItems() const {
    QList<QJsonObject> items;
    for (const QJsonObject &p : m_playlists) {
        if (p.value(QStringLiteral("kind")).toString() != QLatin1String("offline"))
            continue;
        for (const QJsonValue &v : p.value(QStringLiteral("items")).toArray())
            items << v.toObject();
    }
    return items;
}

bool PlaylistsBackend::referencedOffline(const QString &key) const {
    const QList<QJsonObject> items = offlineItems();
    return std::any_of(items.cbegin(), items.cend(), [&key](const QJsonObject &item) {
        return item.value(QStringLiteral("key")).toString() == key;
    });
}

void PlaylistsBackend::dropUnreferenced() {
    QStringList keys = m_downloads.keys() + m_queue;
    if (!m_active.key.isEmpty())
        keys << m_active.key;
    keys.removeDuplicates();
    QSet<QString> folders;
    for (const QString &key : keys) {
        if (referencedOffline(key))
            continue;
        cancel(key);
        // What a failed download left for a retry too: no list wants it now.
        removePartials(key, failedFolder(key));
        const QJsonObject download = m_downloads.take(key);
        const QString path = download.value(QStringLiteral("path")).toString();
        if (!path.isEmpty() && QFile::remove(path))
            folders.insert(QFileInfo(path).absolutePath());
    }
    // The folders' entries flushed to the card, each once, off the app's
    // thread.
    if (!folders.isEmpty()) {
        QThread *thread = QThread::create([folders]() {
            for (const QString &folder : folders)
                syncFolder(folder);
        });
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        thread->start();
    }
}

void PlaylistsBackend::queueOfflineItems() {
    removeStaleTemporaries();
    for (const QJsonObject &item : offlineItems()) {
        if (item.value(QStringLiteral("module")).toString() == kLocalFiles)
            continue;
        const QString key = item.value(QStringLiteral("key")).toString();
        const QJsonObject download = m_downloads.value(key);
        const QString state = download.value(QStringLiteral("state")).toString();
        // One the server refused stays refused until asked again, and so
        // does one that is gone, or too large a file for the filesystem.
        if (state == QLatin1String("failed")
            && (download.value(QStringLiteral("reason")).toString() == QLatin1String("not allowed")
                || download.value(QStringLiteral("lasting")).toBool()))
            continue;
        enqueue(key);
    }
}

void PlaylistsBackend::retryFailed() {
    const QSet<QString> keys = m_retryKeys;
    m_retryKeys.clear();
    // Twice as long next time, while they go on failing.
    m_retryMs = int(std::min<qint64>(qint64(m_retryMs) * 2, kRetryMostMs));
    // Off: nothing downloads, and turned on again the lists are queued whole.
    if (!moduleEnabled())
        return;
    // In the lists' order, as queueOfflineItems() has them; not one tried
    // again, taken off its lists or downloaded meanwhile.
    for (const QJsonObject &item : offlineItems()) {
        const QString key = item.value(QStringLiteral("key")).toString();
        if (keys.contains(key)
            && m_downloads.value(key).value(QStringLiteral("state")).toString() == QLatin1String("failed"))
            enqueue(key);
    }
}

bool PlaylistsBackend::enqueue(const QString &key) {
    if (m_active.key == key || m_queue.contains(key))
        return true;
    // On the device already, for another list: never fetched twice. Nor
    // one whose folder is away (a drive not mounted yet, or taken out):
    // fetched again it failed for the folder, and its finished file was
    // forgotten, though it is there once the drive is back.
    if (!downloadedPath(key).isEmpty() || downloadAway(key))
        return false;
    m_queue << key;
    QTimer::singleShot(0, this, &PlaylistsBackend::startNext);
    return true;
}

void PlaylistsBackend::startNext() {
    if (!m_active.key.isEmpty() || !moduleEnabled() || m_held)
        return;
    while (!m_queue.isEmpty()) {
        const QString key = m_queue.takeFirst();
        if (!referencedOffline(key))
            continue;
        const QJsonObject item = itemByKey(key);
        const QString module = item.value(QStringLiteral("module")).toString();
        if (module != kYouTube && !m_servers.contains(module))
            continue;
        m_active = Active();
        m_active.key = key;
        m_active.folder = downloadFolder();
        // Tried before in a download folder since changed: what it left
        // there is nothing to carry on from now.
        const QString before = failedFolder(key);
        if (QDir(before) != QDir(m_active.folder))
            removePartials(key, before);
        if (module == kYouTube)
            startYouTube(key, item);
        else
            startServer(key, item);
        emit playlistsChanged();
        return;
    }
}

void PlaylistsBackend::failLater(const QString &reason) {
    m_active.reason = reason;
    QTimer::singleShot(0, this, [this]() { finish(false); });
}

bool PlaylistsBackend::writable(const QString &folder) {
    const QFileInfo info(folder);
    if (info.isDir() && info.isWritable())
        return true;
    // A card from before the film partition was writable, say (ro in fstab).
    failLater(QStringLiteral("can't write to ") + downloadFolder());
    return false;
}

void PlaylistsBackend::startYouTube(const QString &key, const QJsonObject &item) {
    const QString program = ytdlp::locate(m_dataRoot);
    if (program.isEmpty() || !m_youtube) {
        failLater(QStringLiteral("no yt-dlp"));
        return;
    }
    const QString folder = sourceFolder(sourceFolderName(kYouTube));
    if (!writable(folder))
        return;
    // Not even started without the room it was found to need (nor without
    // the room every download leaves): it waits until there is some.
    const qint64 needs = qint64(m_downloads.value(key).value(QStringLiteral("needs")).toDouble());
    const QString full = ServerDownload::noRoom(folder, needs);
    if (!full.isEmpty()) {
        m_active.noRoom = true;
        m_active.needs = needs;
        m_active.mayPass = true;
        failLater(full);
        return;
    }
    const QString videoId = item.value(QStringLiteral("source")).toObject().value(QStringLiteral("videoId")).toString();
    m_active.merges = !QStandardPaths::findExecutable(QStringLiteral("ffmpeg")).isEmpty();
    // The way the YouTube module plays it (its ADVANCED settings), as a file;
    // ffmpeg puts the picture and sound YouTube sends apart back together.
    QStringList args = m_youtube->downloadArgs(m_active.merges);
    args << QStringLiteral("--newline") << QStringLiteral("--no-playlist") << QStringLiteral("--no-mtime")
         // The finished file's path in UTF-8, as it is read: piped on
         // Windows, yt-dlp writes the system's code page and drops what
         // that can't spell, so a title in another script was never found
         // and its download, though whole, retried for ever.
         << QStringLiteral("--encoding") << QStringLiteral("utf-8")
         // The title as yt-dlp writes one in a file's name, which exFAT and
         // Windows take too. Not --windows-filenames: it holds the folders
         // to Windows' rules as well, and the video went to "Films# 80s" for
         // a folder called "Films: 80s".
         << QStringLiteral("-o") << folder + QStringLiteral("/%(title).80B [%(id)s].%(ext)s")
         // The file's path once it is complete; quiet otherwise, but for the progress.
         << QStringLiteral("--print") << QStringLiteral("after_move:filepath")
         << QStringLiteral("--no-simulate") << QStringLiteral("--progress")
         << QStringLiteral("--") << QStringLiteral("https://www.youtube.com/watch?v=") + videoId;

    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setProcessEnvironment(childenv::forProgram(program));
#ifdef Q_OS_UNIX
    // Its own process group, so that cancel() reaches the ffmpeg it runs too.
    process->setChildProcessModifier([]() { ::setsid(); });
#endif
    m_active.process = process;
    // A line of yt-dlp's: its progress, the file it finished (the --print
    // after_move), or its error.
    const auto readLine = [this, key, folder](const QString &line) {
        // "[download]  12.3% of   50.31MiB at …", "of ~" a size it reckons.
        static const QRegularExpression kProgress(QStringLiteral(
            "\\[download\\]\\s+([0-9.]+)%(?:\\s+of\\s+(~?)\\s*([0-9.]+)([KMGT]iB|B))?"));
        const QRegularExpressionMatch m = kProgress.match(line);
        if (m.hasMatch()) {
            const double done = m.captured(1).toDouble();
            // One it reckons is far off until some of the file has come.
            const bool sized = m.hasCaptured(3) && (m.captured(2).isEmpty() || done >= 5);
            const qint64 size = sized ? bytesOf(m.captured(3), m.captured(4)) : 0;
            const int percent = int(done);
            if (percent != m_active.percent || (size > 0 && m_active.stream == 0)) {
                watchRoom(folder, done, size);
                m_active.percent = percent;
                emit downloadProgress(key, percent);
            }
        } else if (QFileInfo(line).isAbsolute() && QFileInfo::exists(line)) {
            m_active.finalPath = line;
        } else if (const QString error = ytdlp::errorIn(line); !error.isEmpty() && !m_active.noRoom) {
            m_active.reason = error;
        }
    };
    connect(process, &QProcess::readyRead, this, [process, readLine]() {
        while (process->canReadLine())
            readLine(QString::fromUtf8(process->readLine()).trimmed());
    });
    connect(process, &QProcess::finished, this,
            [this, folder, process, readLine](int code, QProcess::ExitStatus status) {
        // What came without a newline at the end.
        const QString rest = QString::fromUtf8(process->readAll());
        for (const QString &line : rest.split(QLatin1Char('\n')))
            readLine(line.trimmed());
        const bool ok = status == QProcess::NormalExit && code == 0 && !m_active.finalPath.isEmpty();
        if (!ok)
            judgeFailure(folder);
        finish(ok);
    });
    // The room left, looked at while it runs too: a file whose size it
    // doesn't say, the one ffmpeg makes, or something else filling the card.
    auto *roomTimer = new QTimer(process);
    connect(roomTimer, &QTimer::timeout, this, [this, process, folder]() {
        if (m_active.process != process || m_active.noRoom)
            return;
        if (const QString why = ServerDownload::noRoom(folder, 0); !why.isEmpty())
            stopForRoom(why);
    });
    roomTimer->start(kRoomCheckMs);
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_active.reason = QStringLiteral("no yt-dlp");
            finish(false);
        }
    });
    qDebug("[Playlists] downloading %s", qPrintable(key));
    process->start(program, args);
#ifdef Q_OS_WIN
    // Started at once there, or not at all (and ended already): in a job of
    // its own, so that cancel() reaches the ffmpeg it runs too.
    if (process->processId() > 0)
        keepInJob(process);
#endif
}

// yt-dlp fetches the picture, then the sound, and ffmpeg makes a file of both
// beside them before they go: the card holds all three together, twice the
// video's size. Without room for that (as far as is known: the sound's size
// isn't until it comes), it is stopped at once, not once the card is full.
void PlaylistsBackend::watchRoom(const QString &folder, double percent, qint64 size) {
    if (m_active.noRoom)
        return;
    // On from one file, whole, to the next.
    if (m_active.percent == 100 && percent < 100) {
        m_active.streamsDone += m_active.stream;
        m_active.stream = 0;
    }
    if (size > 0)
        m_active.stream = size;
    const qint64 whole = m_active.streamsDone + m_active.stream;
    const qint64 rest = qint64(double(m_active.stream) * (100 - percent) / 100);
    m_active.needs = m_active.merges ? 2 * whole : whole;
    const QString why = ServerDownload::noRoom(folder, rest + (m_active.merges ? whole : 0));
    if (!why.isEmpty())
        stopForRoom(why);
}

void PlaylistsBackend::stopForRoom(const QString &why) {
    m_active.noRoom = true;
    m_active.reason = why;
    endDownload(m_active.process);
}

void PlaylistsBackend::judgeFailure(const QString &folder) {
    // The card full, as yt-dlp or its ffmpeg found out, or as it is now
    // whatever they said of it.
    static const QRegularExpression kFull(QStringLiteral("No space left|not enough space|Errno 28"),
                                          QRegularExpression::CaseInsensitiveOption);
    if (!m_active.noRoom) {
        const QString full = ServerDownload::noRoom(folder, 0);
        if (!full.isEmpty() || kFull.match(m_active.reason).hasMatch()) {
            m_active.noRoom = true;
            m_active.reason = full.isEmpty() ? QStringLiteral("not enough free space") : full;
        }
    }
    m_active.lasting = !m_active.noRoom && ytdlp::lasting(m_active.reason);
    // For all else its error says, the network's (none yet after a power
    // cut, YouTube not answering), which may pass, as a full card may.
    m_active.mayPass = !m_active.lasting;
    if (!m_active.noRoom && !m_active.lasting)
        return;
    // Nothing carries on from what it got: its room is given back, and once
    // more a moment later, for a file the ffmpeg under it let go of last.
    // What it got is the least it needs, where its size wasn't said.
    const QString key = m_active.key;
    const QString ranIn = m_active.folder;
    m_active.needs = std::max(m_active.needs, removePartials(key, ranIn));
    QTimer::singleShot(kRemoveAgainMs, this, [this, key, ranIn]() {
        if (m_active.key != key && !m_queue.contains(key) && downloadedPath(key).isEmpty())
            removePartials(key, ranIn);
    });
}

void PlaylistsBackend::startServer(const QString &key, const QJsonObject &item) {
    const QString module = item.value(QStringLiteral("module")).toString();
    const MediaServer *server = m_servers.value(module);
    if (!server || !server->signedIn()) {
        failLater(QStringLiteral("signed out"));
        return;
    }
    const QString folder = sourceFolder(sourceFolderName(module));
    if (!writable(folder))
        return;
    // As a YouTube one: not asked for without the room it needs.
    const qint64 needs = qint64(m_downloads.value(key).value(QStringLiteral("needs")).toDouble());
    const QString full = needs > 0 ? ServerDownload::noRoom(folder, needs) : QString();
    if (!full.isEmpty()) {
        m_active.noRoom = true;
        m_active.needs = needs;
        m_active.mayPass = true;
        failLater(full);
        return;
    }
    const QString itemId = item.value(QStringLiteral("source")).toObject().value(QStringLiteral("itemId")).toString();
    const QString base = folder + QLatin1Char('/')
                         + safeFileName(item.value(QStringLiteral("title")).toString(), QLatin1Char(' '), 80,
                                        QStringLiteral("video"))
                         // (the server's word too: no "/" or ".." in it
                         // leads out of the folder)
                         + QStringLiteral(" [") + safeFileName(itemId, QLatin1Char('_'), 80, QStringLiteral("item"))
                         + QLatin1Char(']');
    ServerDownload *download = ServerDownload::start(server->downloadRequest(itemId), base, this);
    m_active.download = download;
    connect(download, &ServerDownload::progress, this, [this, key](int percent) {
        if (percent != m_active.percent) {
            m_active.percent = percent;
            emit downloadProgress(key, percent);
        }
    });
    connect(download, &ServerDownload::finished, this,
            [this, download](bool ok, const QString &finalPath, const QString &reason, bool mayPass) {
        m_active.finalPath = finalPath;
        m_active.reason = reason;
        m_active.needs = download->needs();
        m_active.noRoom = !ok && m_active.needs > 0;
        m_active.lasting = !ok && ytdlp::lasting(reason);
        m_active.mayPass = mayPass || m_active.noRoom;
        finish(ok);
    });
    qDebug("[Playlists] downloading %s", qPrintable(key));
}

void PlaylistsBackend::finish(bool ok) {
    if (m_active.key.isEmpty() || m_active.flushing)
        return;
    if (m_active.process) {
        m_active.process->deleteLater();
        m_active.process = nullptr;
    }
    m_active.download = nullptr;
    if (!ok) {
        record(false);
        return;
    }
    // The file to the card before it is counted as there, off the app's
    // thread: the write-back of a film takes a while. Until then the item is
    // still downloading, at 100%.
    m_active.flushing = true;
    m_active.percent = 100;
    const QString key = m_active.key;
    const QString path = m_active.finalPath;
    const quint64 generation = ++m_flushGeneration;
    auto error = std::make_shared<QString>();
    QThread *thread = QThread::create([path, error]() {
        *error = syncPath(path);
        if (error->isEmpty()) *error = syncPath(QFileInfo(path).absolutePath(), true);
    });
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, key, generation, error]() {
        // Cancelled while it was flushing: its record is gone with it.
        if (m_active.key == key && m_active.flushing && m_flushGeneration == generation) {
            if (!error->isEmpty()) m_active.reason = QStringLiteral("Could not sync download: ") + *error;
            record(error->isEmpty());
        }
    });
    thread->start();
}

void PlaylistsBackend::record(bool ok) {
    const QString key = m_active.key;
    if (ok) {
        m_downloads.insert(key, QJsonObject{{QStringLiteral("path"), m_active.finalPath},
                                            {QStringLiteral("state"), QStringLiteral("done")}});
        m_files.insert(m_active.finalPath, Presence::There);
        qDebug("[Playlists] downloaded %s: %s", qPrintable(key), qPrintable(m_active.finalPath));
        // The network is there: the next failure is waited on from the start.
        m_retryMs = kRetryFirstMs;
    } else {
        // What was fetched stays for a retry to carry on from (yt-dlp does,
        // and ServerDownload); only a download no list wants loses it
        // (cancel), and one that is to wait for room, or for nothing
        // (judgeFailure).
        const QString reason = m_active.reason.isEmpty() ? QStringLiteral("error") : m_active.reason;
        QJsonObject failed{{QStringLiteral("state"), QStringLiteral("failed")},
                           {QStringLiteral("reason"), reason},
                           {QStringLiteral("folder"), m_active.folder}};
        if (m_active.lasting)
            failed.insert(QStringLiteral("lasting"), true);
        if (m_active.noRoom && m_active.needs > 0)
            failed.insert(QStringLiteral("needs"), double(m_active.needs));
        m_downloads.insert(key, failed);
        qWarning("[Playlists] download of %s failed: %s", qPrintable(key), qPrintable(reason));
        // One that may pass is tried again after a while (retryFailed), with
        // the others that fail meanwhile.
        if (m_active.mayPass) {
            m_retryKeys.insert(key);
            if (!m_retryTimer->isActive())
                m_retryTimer->start(m_retryMs);
        }
    }
    m_active = Active();
    // Taken off every offline list while it came: not kept.
    if (!referencedOffline(key))
        dropUnreferenced();
    save();
    emit playlistsChanged();
    QTimer::singleShot(0, this, &PlaylistsBackend::startNext);
}

void PlaylistsBackend::stopActive(bool forGood) {
    if (QProcess *process = m_active.process) {
        process->disconnect(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        endDownload(process);
    }
    if (m_active.download && forGood)
        m_active.download->discard();
    else if (m_active.download)
        m_active.download->cancel();
    m_active = Active();
}

void PlaylistsBackend::cancel(const QString &key) {
    m_queue.removeAll(key);
    if (m_active.key != key)
        return;
    // A finished file still on its way to the card, or what a download got
    // through: no list wants it now.
    const QString finalPath = m_active.finalPath;
    const QString folder = m_active.folder;
    const QPointer<QProcess> process = m_active.process;
    stopActive(true);
    // Removed once yt-dlp has ended, and the ffmpeg under it with it: until
    // then they may hold the files open, and Windows removes no file a
    // program has open, while elsewhere a file removed under them was
    // written on, or made again, as they ended. Once more a moment later,
    // for what ffmpeg let go of last. Not where the video is queued or under
    // way again meanwhile: what is there is that download's.
    const auto remove = [this, key, finalPath, folder]() {
        if (m_active.key == key || m_queue.contains(key))
            return;
        if (!finalPath.isEmpty())
            QFile::remove(finalPath);
        removePartials(key, folder);
    };
    const auto removeTwice = [this, remove]() {
        remove();
        QTimer::singleShot(kRemoveAgainMs, this, remove);
    };
    if (process && process->state() != QProcess::NotRunning) {
        connect(process, &QProcess::stateChanged, this, [removeTwice](QProcess::ProcessState state) {
            if (state == QProcess::NotRunning)
                removeTwice();
        });
    } else {
        removeTwice();
    }
    QTimer::singleShot(0, this, &PlaylistsBackend::startNext);
}

void PlaylistsBackend::pauseDownloads() {
    // The module turned off: the download under way stops and waits at the
    // head of the queue, what it fetched kept for it to carry on from once
    // the module is on again. One already on its way to the card ends.
    if (m_active.key.isEmpty() || m_active.flushing)
        return;
    qDebug("[Playlists] module off, download of %s paused", qPrintable(m_active.key));
    m_queue.prepend(m_active.key);
    stopActive();
    emit playlistsChanged();
}

// Held while a game plays (main.cpp, from the Arcade module's running): the
// game has the processor and the card to itself. A YouTube download stops and
// waits at the head of the queue, as when the module is turned off, and
// carries on from what yt-dlp fetched; a server's, which not every server
// lets carry on, is left to end, and the next one waits. Let go, the queue
// goes on.
void PlaylistsBackend::setHeld(bool held) {
    if (m_held == held)
        return;
    m_held = held;
    if (held) {
        if (!m_active.key.isEmpty() && !m_active.flushing && m_active.process) {
            qInfo("[Playlists] a game is playing: download of %s waits", qPrintable(m_active.key));
            m_queue.prepend(m_active.key);
            stopActive();
            emit playlistsChanged();
        }
    } else {
        QTimer::singleShot(0, this, &PlaylistsBackend::startNext);
    }
}

QString PlaylistsBackend::failedFolder(const QString &key) const {
    const QJsonObject download = m_downloads.value(key);
    const QString folder = download.value(QStringLiteral("folder")).toString();
    return download.value(QStringLiteral("state")).toString() == QLatin1String("failed") && !folder.isEmpty()
               ? folder : downloadFolder();
}

qint64 PlaylistsBackend::removePartials(const QString &key, const QString &folder) const {
    // What yt-dlp leaves of a video it didn't finish: its .part files and the
    // streams it was to merge (".f137.mp4"), all named with "[<id>]". Of a
    // server's, the part file and its note (ServerDownload).
    QString module;
    if (key.startsWith(keyPrefix(kYouTube)))
        module = kYouTube;
    for (auto it = m_servers.constBegin(); it != m_servers.constEnd(); ++it)
        if (key.startsWith(keyPrefix(it.key())))
            module = it.key();
    if (module.isEmpty() || folder.isEmpty())
        return 0;
    qint64 bytes = 0;
    const QString tag = QLatin1Char('[') + key.mid(keyPrefix(module).size()) + QLatin1Char(']');
    QDir dir(QDir(folder).filePath(sourceFolderName(module)));
    for (const QFileInfo &f : dir.entryInfoList(QDir::Files)) {
        const QString name = f.fileName();
        if (module == kYouTube ? !name.contains(tag)
                               : !name.endsWith(tag + QLatin1String(".part"))
                                     && !name.endsWith(tag + QLatin1String(".part.json")))
            continue;
        const qint64 size = f.size();
        if (QFile::remove(f.absoluteFilePath()))
            bytes += size;
    }
    return bytes;
}

void PlaylistsBackend::removeStaleTemporaries() const {
    // A server's download cut short keeps its part file ("Film [id].part",
    // and the note beside it), for the next to carry on from: of no use once
    // no offline list has the film (taken off with the app ended, say). And
    // where the filesystem has no unnamed files (the film partition's
    // exFAT), the power going leaves a file QSaveFile was writing under its
    // name with six letters after it: a part file's note, or a whole film an
    // older version wrote so ("Film [id].mkv.RkYmKP"). None is a download's
    // own while no server's download runs.
    if (m_active.download)
        return;
    static const QRegularExpression kTemporary(
        QStringLiteral("\\]\\.[A-Za-z0-9]{1,5}(?:\\.json)?\\.[A-Za-z]{6}$"));
    static const QRegularExpression kPart(QStringLiteral("\\[([^\\[\\]]+)\\]\\.part(?:\\.json)?$"));
    for (auto it = m_servers.constBegin(); it != m_servers.constEnd(); ++it) {
        const QDir dir(QDir(downloadFolder()).filePath(sourceFolderName(it.key())));
        for (const QFileInfo &f : dir.entryInfoList(QDir::Files)) {
            const QRegularExpressionMatch part = kPart.match(f.fileName());
            const bool stale = part.hasMatch() ? !referencedOffline(keyPrefix(it.key()) + part.captured(1))
                                               : kTemporary.match(f.fileName()).hasMatch();
            if (stale && QFile::remove(f.absoluteFilePath()))
                qInfo("[Playlists] removed what a download cut short left: %s", qPrintable(f.absoluteFilePath()));
        }
    }
}
