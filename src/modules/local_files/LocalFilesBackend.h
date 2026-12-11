#pragma once
#include <QObject>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <memory>
#include "../../util/PositionHistory.h"

class AsyncDirectoryCache;
class AppCore;
class RemovableDrives;

class LocalFilesBackend : public QObject {
    Q_OBJECT
public:
    explicit LocalFilesBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                               QObject *parent = nullptr);
    ~LocalFilesBackend() override;

    // The tree's entries for a folder, as the module's browser shows them:
    // the media folder led by RECENTLY WATCHED, FAVORITES and SEARCH (the
    // tree's own folders, whose paths aren't file paths) and the USB drives
    // plugged in (RemovableDrives), each a folder; those two lists' files
    // that are still there, a search's results (undefined while it runs,
    // searchReady following), and any other folder's files and folders. The
    // Playlists module browses with it too.
    Q_INVOKABLE QVariant     entries(const QString &path);
    Q_INVOKABLE QVariant     requestEntries(const QString &path);
    Q_INVOKABLE void         clearDirectoryCache();
    Q_INVOKABLE bool         isImage(const QString &path) const;
    Q_INVOKABLE bool         isPlaylist(const QString &path) const;
    Q_INVOKABLE bool         playlistContainsImages(const QString &path) const;
    Q_INVOKABLE QString      mediaRoot() const;
    Q_INVOKABLE void         setMediaRoot(const QString &path);
    // The files and folders under the media folder, and on the drives plugged
    // in, whose names hold every one of the words, case aside (the first 200
    // by name), for the tree's folder
    // `path`: what the last search for it found, or null while it runs,
    // searchReady(path) following once it is done. A worker walks the folders
    // and retains only the first 200 matches; a search for another path
    // replaces one still running, and `fresh` starts this one over.
    Q_INVOKABLE QVariant     search(const QString &path, const QString &words, bool fresh = false);
    // The entries whose files are still there (a list kept by AppCore can
    // name a file since deleted, or on a drive taken out).
    Q_INVOKABLE QVariantList existing(const QVariantList &entries) const;
    // The entries whose file is there, on any thread.
    static QVariantList keptExisting(const QVariantList &entries);

    Q_INVOKABLE QVariantMap getSavedPosition(const QString &filePath);
    Q_INVOKABLE void        savePosition(const QString &filePath, int positionMs, int playlistPos);
    Q_INVOKABLE void        clearPosition(const QString &filePath);
    Q_INVOKABLE void        get_resume_playback_options();
    Q_INVOKABLE void        get_shuffle_playback_options();
    Q_INVOKABLE void        get_auto_subtitles_options();
    // The choice Shuffle Playback, and Auto Show Subtitles, saved as `saved`
    // is, as Settings shows it (playbackoptions::chosen()): one saved in its
    // old On/Off form, true or false, is the choice that form is now.
    Q_INVOKABLE QString     shufflePlaybackChoice(const QVariant &saved) const;
    Q_INVOKABLE QString     autoSubtitlesChoice(const QVariant &saved) const;
    Q_INVOKABLE void        get_subtitle_languages();
    Q_INVOKABLE void        get_image_duration_options();

signals:
    void dynamicOptionsReady(const QString &key, const QVariant &options);
    void searchReady(const QString &path);
    void entriesReady(const QString &path);
    // A USB drive was plugged in or taken out; `gone` are the folders of
    // those taken out, which the tree closes.
    void drivesChanged(const QStringList &gone);

public slots:
    void onSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);

private:
    // The folder when the setting names none: Movies in OSDOS_MEDIA_DIR when
    // the system says where media go (OSD/OS image: the card's OSD-OS
    // partition, the Arcade's Games beside it), else in a folder in the data
    // folder. setMediaRoot() makes it.
    QString defaultMediaRoot() const;

    bool allowedDirectory(const QString &path) const;
    // A folder's entries, none for one outside the media folder and the drives.
    QVariantList getItems(const QString &path);
    static QVariantList readDirectory(const QString &path);
    QVariantList decorateEntries(const QString &path, QVariantList items) const;
    AsyncDirectoryCache *m_directories = nullptr;
    QString m_appRoot;
    QString m_dataRoot;
    AppCore *m_appCore = nullptr;
    QString m_mediaRoot;
    RemovableDrives *m_drives = nullptr;

    struct SearchRun;
    std::shared_ptr<SearchRun> m_search;
    // The last search to finish.
    QString      m_foundPath;
    QVariantList m_found;
    // What was found, and a search under way, let go of: run again as the
    // search is next asked for.
    void forgetSearch();
    static QVariantMap entryFor(const QString &dirPath, const QString &name, bool isDir);

    // Where each file was stopped (local_files_history.json): { pos, plPos }
    // by its path, the most recently played kept.
    PositionHistory m_history;
};
