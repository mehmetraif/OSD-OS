#include "LocalFilesBackend.h"
#include "RemovableDrives.h"
#include "util/AtomicFile.h"
#include "util/AsyncDirectoryCache.h"
#include "util/LegacyNames.h"
#include "util/PlaybackOptions.h"
#include "../../AppCore.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <atomic>
#include <QFileInfo>
#include <QVariantMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>

static const QString kModuleId = QStringLiteral("com.osdos.local_files");
static const QStringList kImageExts = {
    "jpg", "jpeg", "png", "gif", "webp", "bmp", "tif", "tiff"
};
static const QStringList kPlaylistExts = { 
    "m3u", "m3u8" 
};
// full list of supported playback types (combo of video, image and playlist)
static const QStringList kMediaExts =
    QStringList{ "mp4", "mkv", "avi", "mov", "m4v", "webm", "wmv", "flv", "f4v", "mpg", "mpeg", "vob" }
    + kImageExts
    + kPlaylistExts;
// The file systems' own folders, never media: ext4's, and those Windows leaves
// on a drive it has had.
static const QStringList kSystemFolders = {
    "lost+found", "System Volume Information", "$RECYCLE.BIN"
};

// Whether a path, relative to the folder it was found under, is one of those
// folders or lies inside one.
static bool underSystemFolder(const QString &relative) {
    const QStringList parts = relative.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (const QString &part : parts)
        if (kSystemFolders.contains(part, Qt::CaseInsensitive)) return true;
    return false;
}

// A search under way (search()): the folder it walks, then the others.
struct LocalFilesBackend::SearchRun {
    QString path;
    std::atomic_bool cancelled { false };
};

// No more matches than a tree column is good for: the first, by name.
static constexpr int kSearchLimit = 200;
// Resume points kept, the most recently played: one a file, a library's worth
// many times over, and the file still small to read at each start.
static constexpr int kMaxResumePoints = 1000;
LocalFilesBackend::~LocalFilesBackend() {
    if (m_search)
        m_search->cancelled = true;
}

LocalFilesBackend::LocalFilesBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                                     QObject *parent)
    : QObject(parent), m_appRoot(appRoot), m_dataRoot(dataRoot), m_appCore(appCore),
      m_history(dataRoot + "/local_files_history.json", kMaxResumePoints)
{
    m_directories = new AsyncDirectoryCache(this);
    // A list's key carries its files after a NUL (requestEntries()).
    m_directories->ready = [this](const QString &key) { emit entriesReady(key.section(QChar(0), 0, 0)); };
    m_drives = new RemovableDrives(this);
    connect(m_drives, &RemovableDrives::changed, this, &LocalFilesBackend::clearDirectoryCache);
    // What was found may be on a drive taken out, and one plugged in wasn't
    // looked through: before the views are told, so they ask again.
    connect(m_drives, &RemovableDrives::changed, this, &LocalFilesBackend::forgetSearch);
    connect(m_drives, &RemovableDrives::changed, this, &LocalFilesBackend::drivesChanged);
    // The configured media directory, else the default, made if it isn't
    // there (the image's Movies, on a card fresh from its first boot).
    setMediaRoot(m_appCore ? m_appCore->get_setting(kModuleId, QStringLiteral("media_directory")).toString()
                           : QString());
}

bool LocalFilesBackend::isImage(const QString &path) const {
    return kImageExts.contains(QFileInfo(path).suffix().toLower());
}

bool LocalFilesBackend::isPlaylist(const QString &path) const {
    return kPlaylistExts.contains(QFileInfo(path).suffix().toLower());
}

// True if an .m3u/.m3u8 references at least one image entry. Used to decide whether
// the slideshow-redraw mpv script is needed (see MpvController::loadAndPlay): mpv's
// KMS output won't repaint consecutive same-size stills without it.
bool LocalFilesBackend::playlistContainsImages(const QString &path) const {
    if (!isPlaylist(path))
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return false;
    while (!f.atEnd()) {
        const QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line.startsWith('#'))
            continue;
        if (isImage(line))
            return true;
    }
    return false;
}

QVariantMap LocalFilesBackend::getSavedPosition(const QString &filePath) {
    const QVariant val = m_history.entry(filePath);
    if (!val.isValid())
        return {};
    if (val.canConvert<QVariantMap>()) {
        QVariantMap entry = val.toMap();
        if (!entry.contains("plPos")) entry["plPos"] = -1;
        return entry;
    }
    // Legacy: plain int stored (pos only)
    return {{"pos", val.toInt()}, {"plPos", -1}};
}

void LocalFilesBackend::savePosition(const QString &filePath, int positionMs, int playlistPos) {
    QVariantMap entry;
    entry["pos"]   = positionMs;
    entry["plPos"] = playlistPos;
    m_history.save(filePath, entry);
}

void LocalFilesBackend::clearPosition(const QString &filePath) {
    m_history.clear(filePath);
}

void LocalFilesBackend::get_auto_subtitles_options() {
    emit dynamicOptionsReady("auto_subtitles", playbackoptions::autoSubtitles());
}

void LocalFilesBackend::get_resume_playback_options() {
    emit dynamicOptionsReady("resume_playback", playbackoptions::resumePlayback());
}

// Shuffle Playback. It was once On or Off, saved as true or false: `old`
// is the choice each of those is now.
static QVariantList shufflePlaybackOptions() {
    QVariantList options;
    QVariantMap ask; ask["id"] = "ask"; ask["label"] = "Ask";
    QVariantMap yes; yes["id"] = "yes"; yes["label"] = "Always"; yes["old"] = true;
    QVariantMap no;  no["id"]  = "no";  no["label"]  = "Never";  no["old"]  = false;
    options << ask << yes << no;
    return options;
}

void LocalFilesBackend::get_shuffle_playback_options() {
    emit dynamicOptionsReady("shuffle_playback", shufflePlaybackOptions());
}

QString LocalFilesBackend::shufflePlaybackChoice(const QVariant &saved) const {
    return playbackoptions::chosen(shufflePlaybackOptions(), saved);
}

QString LocalFilesBackend::autoSubtitlesChoice(const QVariant &saved) const {
    return playbackoptions::chosen(playbackoptions::autoSubtitles(), saved);
}

void LocalFilesBackend::get_image_duration_options() {
    QVariantList options;
    QVariantMap five;   five["id"]   = "5";  five["label"]   = "5 sec";
    QVariantMap ten;    ten["id"]    = "10"; ten["label"]    = "10 sec";
    QVariantMap thirty; thirty["id"] = "30"; thirty["label"] = "30 sec";
    QVariantMap sixty;  sixty["id"]  = "60"; sixty["label"]  = "1 min";
    options << five << ten << thirty << sixty;
    emit dynamicOptionsReady("image_duration", options);
}

void LocalFilesBackend::get_subtitle_languages() {
    const QVariantList options = playbackoptions::subtitleLanguages(m_appRoot);
    if (!options.isEmpty())
        emit dynamicOptionsReady("sub_lang", options);
}

QVariant LocalFilesBackend::entries(const QString &path) {
    if (path == QLatin1String("recent") || path == QLatin1String("favorites"))
        return existing(m_appCore ? m_appCore->get_list(kModuleId, path) : QVariantList());
    if (path.startsWith(QLatin1String("search/")))
        return search(path, path.mid(7));
    return decorateEntries(path, getItems(path));
}

void LocalFilesBackend::clearDirectoryCache() { m_directories->clear(); }

QVariant LocalFilesBackend::requestEntries(const QString &path) {
    if (path == QLatin1String("recent") || path == QLatin1String("favorites")) {
        // Whether each file is still there is asked off the app's thread, as
        // a folder is read: a drive that sleeps or a NAS would hold the
        // menus up file by file. Kept under the list's files, so a list that
        // changed is asked again.
        const QVariantList list = m_appCore ? m_appCore->get_list(kModuleId, path) : QVariantList();
        QString key = path;
        for (const QVariant &v : list)
            key += QChar(0) + v.toMap().value(QStringLiteral("path")).toString();
        return m_directories->fetch(key, [list]() { return keptExisting(list); });
    }
    if (path.startsWith(QLatin1String("search/"))) return entries(path);
    if (!allowedDirectory(path)) return QVariantList();
    const QVariant result = m_directories->fetch(path, [path]() { return readDirectory(path); });
    if (!result.isValid()) return {};
    return decorateEntries(path, result.toList());
}

QVariantList LocalFilesBackend::decorateEntries(const QString &path, QVariantList items) const {
    if (path != m_mediaRoot)
        return items;
    // The drives plugged in, under their labels, before the media folder's own.
    QVariantList drives;
    const QList<RemovableDrives::Drive> plugged = m_drives->drives();
    for (const RemovableDrives::Drive &d : plugged) {
        drives << QVariantMap{{QStringLiteral("name"), QStringLiteral("USB: ") + d.name},
                              {QStringLiteral("path"), d.path},
                              {QStringLiteral("isFolder"), true}};
    }
    items = drives + items;
    // Nothing in the media folder and no drive: nothing to search either.
    if (items.isEmpty())
        return items;
    auto folder = [](const char *name, const char *path) {
        return QVariantMap{{QStringLiteral("name"), QString::fromLatin1(name)},
                           {QStringLiteral("path"), QString::fromLatin1(path)},
                           {QStringLiteral("isFolder"), true}};
    };
    return QVariantList{folder("Recently Watched", "recent"), folder("Favorites", "favorites"),
                        QVariantMap{{QStringLiteral("name"), QStringLiteral("Search")},
                                    {QStringLiteral("path"), QStringLiteral("search")},
                                    {QStringLiteral("isFolder"), false},
                                    {QStringLiteral("kind"), QStringLiteral("search")}}} + items;
}

QString LocalFilesBackend::mediaRoot() const {
    return m_mediaRoot;
}

QString LocalFilesBackend::defaultMediaRoot() const {
    const QString dir = legacy::env("MEDIA_DIR");
    return (dir.isEmpty() ? m_dataRoot + QStringLiteral("/media") : dir) + QStringLiteral("/Movies");
}

void LocalFilesBackend::setMediaRoot(const QString &path) {
    clearDirectoryCache();
    // An empty (reset) setting means back to the default.
    m_mediaRoot = path.isEmpty() ? defaultMediaRoot() : path;
    QDir().mkpath(m_mediaRoot);
    m_drives->setMediaRoot(m_mediaRoot);
    // What was found was found in the old folder.
    forgetSearch();
    qDebug("[LocalFiles] media root: %s", qPrintable(m_mediaRoot));
}

void LocalFilesBackend::forgetSearch() {
    if (m_search)
        m_search->cancelled = true;
    m_search.reset();
    m_foundPath.clear();
    m_found.clear();
}

void LocalFilesBackend::onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value) {
    if (moduleId == kModuleId && key == QLatin1String("media_directory"))
        setMediaRoot(value.toString());
}

bool LocalFilesBackend::allowedDirectory(const QString &path) const {
    const QString clean = QDir(path).absolutePath();
    const QString root = QDir(m_mediaRoot).absolutePath();
    return clean == root || clean.startsWith(root.endsWith('/') ? root : root + '/')
           || m_drives->holds(clean);
}

QVariantList LocalFilesBackend::getItems(const QString &path) {
    return allowedDirectory(path) ? readDirectory(path) : QVariantList();
}

QVariantList LocalFilesBackend::readDirectory(const QString &path) {
    QVariantList result;
    const QDir dir(path);
    const auto entries = dir.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                                            QDir::DirsFirst | QDir::Name);
    for (const QFileInfo &info : entries) {
        if (info.isDir() && underSystemFolder(info.fileName())) continue;
        const auto item = entryFor(path, info.fileName(), info.isDir());
        if (!item.isEmpty()) result.append(item);
    }
    return result;
}

// ---------------------------------------------------------------------------
// Search: names under the media folder, scanned off the UI thread.
// ---------------------------------------------------------------------------

// A tree entry for a name, as getItems() makes them; empty for a file that
// isn't media.
QVariantMap LocalFilesBackend::entryFor(const QString &dirPath, const QString &name, bool isDir) {
    const QString full = QDir(dirPath).absoluteFilePath(name);
    QVariantMap item;
    if (isDir) {
        if (kPlaylistExts.contains(QFileInfo(name).suffix().toLower())
                && QFileInfo::exists(full + QLatin1Char('/') + name)) {
            item["name"] = name;
            item["path"] = full + QLatin1Char('/') + name;
            item["isFolder"] = false;
            return item;
        }
        item["name"] = name;
        item["path"] = full;
        item["isFolder"] = true;
        return item;
    }
    if (!kMediaExts.contains(QFileInfo(name).suffix().toLower()))
        return {};
    item["name"] = name;
    item["path"] = full;
    item["isFolder"] = false;
    return item;
}

QVariant LocalFilesBackend::search(const QString &path, const QString &words, bool fresh) {
    if (!fresh && path == m_foundPath)
        return m_found;
    if (!fresh && m_search && m_search->path == path)
        return QVariant();
    m_foundPath.clear();
    m_found.clear();
    if (m_search)
        m_search->cancelled = true;
    const auto run = std::make_shared<SearchRun>();
    run->path = path;
    m_search = run;
    QStringList roots { m_mediaRoot };
    for (const RemovableDrives::Drive &d : m_drives->drives())
        roots << d.path;
    const QStringList terms = words.simplified().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    auto *watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher, run]() {
        watcher->deleteLater();
        if (run->cancelled || m_search != run)
            return;
        m_foundPath = run->path;
        m_found = watcher->result();
        m_search.reset();
        emit searchReady(m_foundPath);
    });
    // Only value snapshots enter the worker: it never accesses the backend or
    // RemovableDrives, and can safely finish after the backend is destroyed.
    watcher->setFuture(QtConcurrent::run([run, roots, terms]() {
        QVariantList found;
        auto less = [](const QVariant &a, const QVariant &b) {
            const QVariantMap left = a.toMap(), right = b.toMap();
            const int order = QString::compare(left.value("name").toString(),
                                               right.value("name").toString(), Qt::CaseInsensitive);
            return order != 0 ? order < 0
                              : left.value("path").toString() < right.value("path").toString();
        };
        for (const QString &root : roots) {
            if (run->cancelled)
                return QVariantList();
            // Not through symbolic links: one pointing back up would never end.
            QDirIterator it(root, QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot,
                            QDirIterator::Subdirectories);
            while (!run->cancelled && it.hasNext()) {
                it.next();
                // What browsing hides too: a drive's recycle bin and the
                // like, and all that is in them.
                if (underSystemFolder(it.filePath().mid(root.size())))
                    continue;
                const QFileInfo info = it.fileInfo();
                // X.m3u in a folder X.m3u is the folder's entry (entryFor()),
                // found as the folder was.
                if (info.isFile() && kPlaylistExts.contains(info.suffix().toLower())
                        && info.dir().dirName() == info.fileName())
                    continue;
                const QString name = info.fileName().toLower();
                if (terms.isEmpty() || !std::all_of(terms.cbegin(), terms.cend(),
                        [&name](const QString &term) { return name.contains(term); }))
                    continue;
                const QVariantMap item = entryFor(info.absolutePath(), info.fileName(), info.isDir());
                if (item.isEmpty())
                    continue;
                // A max heap keeps the alphabetically first 200, using O(200)
                // result storage and O(log 200) work per matching entry.
                const QVariant candidate(item);
                if (found.size() < kSearchLimit) {
                    found.append(candidate);
                    std::push_heap(found.begin(), found.end(), less);
                } else if (less(candidate, found.front())) {
                    std::pop_heap(found.begin(), found.end(), less);
                    found.back() = candidate;
                    std::push_heap(found.begin(), found.end(), less);
                }
            }
        }
        std::sort_heap(found.begin(), found.end(), less);
        return found;
    }));
    return QVariant();
}

QVariantList LocalFilesBackend::existing(const QVariantList &entries) const {
    return keptExisting(entries);
}

QVariantList LocalFilesBackend::keptExisting(const QVariantList &entries) {
    QVariantList kept;
    for (const QVariant &v : entries) {
        if (QFileInfo::exists(v.toMap().value("path").toString()))
            kept << v;
    }
    return kept;
}
