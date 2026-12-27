#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QNetworkAccessManager>
#include <functional>
#include "../../util/PositionHistory.h"

class QProcess;

class AppCore;
class DisplayHandoff;
class WebPlayerBackend;

// Backend for the YouTube module (V1 "feed" approach — no account needed).
//
// The user lists channel IDs (one per line) in Settings' Subscriptions
// (modules.<id>.subscriptions) and in <dataRoot>/youtube_subscriptions.txt.
// Video lists come from each channel's official RSS feed (titles, exact publish
// dates, channel name — ~15 newest videos), fetched unauthenticated, four at a
// time (the channel opened first). Results are
// cached in memory per channel for the session (kCacheTtlMs TTL), so the first
// entry into Subscriptions or Channels fills the cache for every other view.
//
// Playlists come from Settings' Playlists (modules.<id>.playlists) and
// <dataRoot>/youtube_playlists.txt (one playlist URL or ID
// per line, optional "My Name | <url>" display-name prefix). RSS feeds for
// playlists stop at 15 entries, so playlist contents are fetched by spawning
// yt-dlp --flat-playlist instead (async QProcess, same session cache TTL).
//
// Two user files besides subscriptions/playlists:
//   youtube_history.json     — watch history + resume positions, keyed by videoId
//   youtube_watch_later.json — ordered saved-video list (newest first)
//
// The module browses all of it, and YouTube's search (yt-dlp ytsearch), as one
// tree (TreeBrowser) through listing().
//
// An account is optional. SIGN IN (the module's settings) opens Google's
// sign-in in Chromium, in a profile of its own (browser, a WebPlayerBackend);
// from then on every yt-dlp run here and in mpv reads the sign-in from that
// profile (--cookies-from-browser), so YouTube sees the account: fewer bot
// checks, and age-restricted videos play. SIGN OUT deletes the profile.
class YouTubeBackend : public QObject {
    Q_OBJECT
    friend class YouTubeTest;
    // What stands in the way of browsing, when anything does; "" otherwise.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    // yt-dlp's update is waited for (opened()): searches and lists wait here,
    // a video in Player.qml, which says so.
    Q_PROPERTY(bool updating READ updating NOTIFY updatingChanged)
    // SIGN IN's browser (SignIn.qml opens Google's sign-in with it).
    Q_PROPERTY(QObject *browser READ browser CONSTANT)
public:
    explicit YouTubeBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                            DisplayHandoff *handoff, QObject *parent = nullptr);

    QObject *browser() const;

    // manifest: sign_out (action). Deletes SIGN IN's browser profile, and with
    // it the sign-in yt-dlp reads.
    Q_INVOKABLE void signOut();
    // SIGN IN's browser's (WebPlayerBackend::get_auth_state()): "authed"
    // while it keeps a profile, and so a sign-in yt-dlp reads.
    Q_INVOKABLE QString get_auth_state() const;

    // Root.qml, as the module opens: brings yt-dlp up to date on OSD/OS's
    // image, where its update (osdos-yt-dlp-update.service) otherwise runs
    // only while YouTube or a playlist uses it, so a module turned on later
    // may find it weeks old, when YouTube no longer answers it. One that old
    // is waited for (updating), unless there is no network to update it over;
    // a newer one is used as it is meanwhile. Once an app run; nothing where
    // the unit isn't.
    Q_INVOKABLE void opened();

    // The yt-dlp format the ADVANCED settings ask for: at most the
    // playback_resolution's height (240p to 2160p, unknown → 480p) and, with
    // max_frame_rate "30", 30 fps; H.264 first (video_codec "H.264", which the
    // Pi decodes in hardware) or whatever looks best ("Any"); the audio track
    // in audio_language ("original": the one the video was made in). Each
    // falls back to what the video has, down to its best single file.
    Q_INVOKABLE QString ytdlFormat(const QString &resolution, const QString &codec,
                                   const QString &maxFrameRate, const QString &audioLanguage) const;

    // mpv's arguments for a video from the ADVANCED settings, given as
    // { resolution, codec, maxFrameRate, audioLanguage, subtitles,
    // subtitleLanguage, speed }: the format above, the subtitles yt-dlp is to
    // fetch ("On", or "With Auto" for the automatic captions too) and the
    // speed ("1.25x"), and the account once signed in. Player.qml selects the
    // subtitles (--slang).
    Q_INVOKABLE QStringList playbackArgs(const QVariantMap &settings) const;

    // The module's ADVANCED settings as playbackArgs() takes them, with
    // their defaults: { resolution, codec, maxFrameRate, audioLanguage,
    // subtitles, subtitleLanguage, speed }. The one place they are read.
    Q_INVOKABLE QVariantMap playbackSettings() const;

    // yt-dlp's options for downloading a video the way it would play (the
    // Playlists module's offline lists): the same format, and the account
    // once signed in. Video and sound come apart above 360p, and only ffmpeg
    // (canMerge) puts them back together: without it, the best file that
    // has both.
    QStringList downloadArgs(bool canMerge) const;

    // ADVANCED's language lists (options_slot), by yt-dlp's language codes.
    Q_INVOKABLE void get_audio_languages();
    Q_INVOKABLE void get_subtitle_languages();
    Q_INVOKABLE void get_subtitle_options();

    // Watch history (youtube_history.json). A finished video stays in history
    // with pos 0 (so it lists under RECENTLY WATCHED but never prompts to resume);
    // entries are pruned to the kMaxHistoryItems most recently played.
    Q_INVOKABLE QVariantMap  getSavedPosition(const QString &videoId);
    Q_INVOKABLE void         savePosition(const QString &videoId, int positionMs,
                                          const QString &title, const QString &channelName);
    QVariantList             getHistory() const;   // displayable entries, newest first (the tree's)
    Q_INVOKABLE void         delete_history();     // settings action slot

    // Watch later (youtube_watch_later.json), newest-saved first, manual removal only
    QVariantList             getWatchLater() const;   // the tree's
    Q_INVOKABLE bool         isInWatchLater(const QString &videoId) const;
    Q_INVOKABLE void         addToWatchLater(const QString &videoId, const QString &title,
                                             const QString &channelName);
    Q_INVOKABLE void         removeFromWatchLater(const QString &videoId);
    Q_INVOKABLE void         delete_watch_later(); // settings action slot

    // The module's tree, by path:
    //   home             SEARCH, then SUBSCRIPTIONS, CHANNELS, PLAYLISTS and
    //                    WATCH LATER, each where it has anything (the view
    //                    puts RECENTLY WATCHED and FAVORITES before them)
    //   subscriptions    the subscriptions feed, newest first
    //   channels         the subscribed channels: channel/<id> each
    //   playlists        youtube_playlists.txt's: playlist/<id> each
    //   watchlater
    //   history          what was played, newest first (RECENTLY WATCHED)
    //   search/<words>   YouTube's matches for the words, MORE at the end
    // Videos carry what Player.qml plays (videoId, url, title, channelName)
    // and isShort. An invalid QVariant (undefined in QML) means the entries are
    // on their way, and listingReady(path) follows. A playlist only a branch
    // asks for (preview) isn't fetched: yt-dlp is slow on a Pi.
    Q_INVOKABLE QVariant listing(const QString &path, bool preview = false);
    // The tree's entries for a folder, as the module's browser shows them:
    // RECENTLY WATCHED and FAVORITES ahead of the home folder's, the module's
    // favourites (AppCore's list) for "favorites", listing()'s for the rest,
    // Shorts left out unless DISPLAY SHORTS is on. undefined while a listing
    // is on its way (listingReady follows). The Playlists module browses
    // with it too.
    Q_INVOKABLE QVariant entries(const QString &path, bool preview = false);
    // Loads the next matches of a search onto its end.
    Q_INVOKABLE void     loadMore(const QString &path);
    // Before a search typed in is opened: the searches so far are let go,
    // so the same words ask YouTube afresh (it may have other matches by
    // now) and none is kept for the whole run. One still on its way is left
    // to land.
    Q_INVOKABLE void     forgetSearches();
    // What a video's info screen shows: detailsReady(path, { title, facts,
    // summary, rows, complete }) follows at once with what the list knows,
    // and again, complete, with what yt-dlp adds (length, views, the whole
    // description).
    Q_INVOKABLE void     loadDetails(const QVariantMap &video);
    QString problem() const;
    bool updating() const { return m_updating; }
    // The channels' feeds' address: YouTube's, or a stand-in's (a test's).
    void setFeedUrl(const QUrl &url) { m_feedUrl = url; }

signals:
    void dynamicOptionsReady(const QString &key, const QVariant &options);
    void listingReady(const QString &path);
    void detailsReady(const QString &path, const QVariantMap &details);
    void problemChanged();
    void updatingChanged();
    void authStateChanged();

private:
    // yt-dlp's update (opened()): its unit, and what starts it.
    QString m_updateUnit{ QStringLiteral("/etc/systemd/system/osdos-yt-dlp-update.service") };
    QString m_systemctl{ QStringLiteral("systemctl") };
    std::function<bool()> m_onNetwork;
    bool m_updateStarted = false;
    bool m_updating      = false;
    // The yt-dlp runs asked for while it is updated.
    struct HeldRun {
        QStringList args;
        std::function<void(QProcess *)> done;
    };
    QList<HeldRun> m_heldRuns;
    int  m_updateWaitMs  = kUpdateWaitMs;
    int  m_ytDlpSilenceMs = kYtDlpSilenceMs;
    // Whether the data folder's yt-dlp is kOutdatedDays old.
    bool ytDlpOutdated() const;
    // The update is over, or has been waited for long enough: the runs held
    // go ahead, with the yt-dlp there is.
    void updateOver();

    // A channel, from its RSS feed, or a playlist, from yt-dlp.
    struct Source {
        QString      title;            // the feed's <title>, or the playlist_title yt-dlp reported
        QVariantList videos;           // newest first (a channel), or the playlist's order
        qint64       fetchedMs = 0;    // 0 = never fetched successfully
        bool         ok        = false;
        qint64       failedMs  = 0;    // when its last fetch failed; 0 = it didn't
        QString      problem;          // why it did, or came only in part, for the TV; "" otherwise
    };

    // The in-memory session cache of the channels or of the playlists, and
    // the refresh that fills it, a few sources at a time.
    struct SourceCache {
        QHash<QString, Source> sources;
        QStringList order;             // IDs in the lists' order (deduped)
        QStringList fetchQueue;        // stale IDs waiting for a request or process slot
        int         pending = 0;       // the refresh's sources not landed yet
        int         active  = 0;       // of those, the ones being fetched
        // The tree's view of the cache: when it last filled (or failed
        // outright), and the paths waiting for that.
        qint64      loadedMs = 0;
        qint64      failedMs = 0;
        QStringList waits;

        // Filled for these IDs within kCacheTtlMs.
        bool        fresh(const QStringList &ids, qint64 now) const;
        // Whether a source is listed as it is, whatever the others do: it
        // came within kCacheTtlMs, or failed within kRetryAfterMs.
        bool        settled(const QString &id, qint64 now) const;
        // Takes the IDs as its order and returns those to fetch: all with
        // force, else the ones never fetched or older than kCacheTtlMs.
        QStringList stale(const QStringList &ids, bool force, qint64 now);
        // A source fetched.
        void        store(const QString &id, const QString &title, const QVariantList &videos);
        // A source's fetch failed: what it had stays (stale beats empty), and
        // is asked for again after kRetryAfterMs, once it is opened.
        void        fail(const QString &id, const QString &problem);
        // A source's fetch has landed, however it went: true once it was the
        // refresh's last.
        bool        landed();
        // The refresh is over: whether any source has ever been fetched,
        // noted as loadedMs (the oldest of what came, as a refresh may be for
        // one source only) or failedMs.
        bool        finish(qint64 now);
    };

    struct PlaylistFileRef {
        QString id;
        QString name;                  // empty when the line had no "Name |" prefix
    };

    struct Search {
        QVariantList videos;           // YouTube's order
        int          requested = 0;    // matches asked for so far
        bool         loading   = false;
        bool         exhausted = false;
        qint64       failedMs  = 0;
        QString      problem;          // what failed it, for the TV
    };

    QString      watchLaterFilePath() const;
    QVariantList loadWatchLater() const;
    void         saveWatchLater(const QVariantList &list);

    QStringList  listLines(const char *key, const char *fileName) const;
    QStringList  readSubscriptionIds() const;
    void         ensureFresh(bool forceRefresh);
    void         spawnNextChannelFetch();
    void         refreshChannel(const QString &channelId);
    // Why a channel's feed didn't come, by the answer's HTTP status (0: none).
    QString      channelProblem(const QString &channelId, int status) const;
    void         finishAggregate();
    QVariantList buildFeed() const;
    QVariantList buildChannelList() const;
    QNetworkRequest makeRequest(const QUrl &url) const;

    QVariant     channelListing(const QString &path, bool preview);
    QVariant     playlistListing(const QString &path, bool preview);
    QVariant     searchListing(const QString &path);
    void         searchPage(const QString &path);
    QVariantList videoEntries(const QVariantList &videos) const;
    void         answerLater(const QStringList &paths);
    QVariantMap  detailsOf(const QVariantMap &video, bool complete) const;
    void         fetchDetails(const QVariantMap &video);
    void         setProblem(const QString &problem);
    // What makes yt-dlp read SIGN IN's sign-in from its browser profile, as
    // the browser left it, on each run: --cookies-from-browser's value, and
    // the option with it. Empty while that browser has kept nothing (never
    // opened, or signed out).
    QString      cookiesFromBrowser() const;
    QStringList  cookieArgs() const;

    QList<PlaylistFileRef> readPlaylistEntries() const;
    void         ensurePlaylistsFresh(bool forceRefresh);
    void         spawnNextPlaylistFetch();
    void         finishPlaylistAggregate();
    QString      playlistsProblem() const;
    // ytdlFormat() from the ADVANCED settings as playbackSettings() gives them.
    QString      ytdlFormat(const QVariantMap &settings) const;
    // Runs yt-dlp with the arguments and hands done the process once it has
    // ended, however that was: finished, killed as it fell silent
    // (kYtDlpSilenceMs), or never started: what it printed until then is
    // there to read. The process is freed after. Held while yt-dlp is updated.
    void         runYtDlp(const QStringList &args, std::function<void(QProcess *)> done);

    QString m_appRoot;
    QString m_dataRoot;
    AppCore *m_appCore = nullptr;
    // Watch history (youtube_history.json): the kMaxHistoryItems most
    // recently played.
    PositionHistory m_history;
    QNetworkAccessManager m_nam;
    WebPlayerBackend *m_browser = nullptr;

    SourceCache m_channels;                   // fed by RSS requests
    QString     m_channelError;               // the refresh's first failure, for the log
    SourceCache m_playlists;                  // fed by yt-dlp processes
    QUrl m_feedUrl{ QStringLiteral("https://www.youtube.com/feeds/videos.xml") };

    QHash<QString, Search> m_searches;        // search/<words> -> matches
    QHash<QString, QVariantMap> m_details;    // videoId -> what yt-dlp told of it
    bool        m_fetchingDetails = false;
    QVariantMap m_detailsNext;                // asked for while a fetch ran
    QString     m_problem;

    static constexpr qint64 kCacheTtlMs      = 15 * 60 * 1000;
    static constexpr int    kMaxFeedItems    = 100;
    static constexpr int    kMaxHistoryItems = 100;
    static constexpr int    kMaxPlaylistItems = 500;             // caps infinite Mix/Radio lists
    static constexpr int    kMaxConcurrentPlaylistFetches = 2;   // yt-dlp is heavy on the Pi
    // Feeds asked for at once: hundreds of subscriptions at a time would
    // run into YouTube's limits.
    static constexpr int    kMaxConcurrentChannelFetches = 4;
    // A yt-dlp that prints nothing for this long is stopped. Not one that
    // takes longer in all: a long playlist on a slow line does.
    static constexpr int    kYtDlpSilenceMs  = 60000;
    // YouTube's changes break a yt-dlp a few weeks old. Its nightly builds
    // come several a week: one two weeks old hasn't been updated.
    static constexpr int    kOutdatedDays    = 14;
    // The longest its update is waited for: a download of a few MB and, on a
    // Pi, a minute's compiling. It goes on after that all the same.
    static constexpr int    kUpdateWaitMs    = 3 * 60 * 1000;
    static constexpr int    kSearchPageSize  = 20;
    // A source that failed outright is shown empty this long before the tree
    // may ask again, so a tree refreshing on the failure can't loop on it.
    static constexpr qint64 kRetryAfterMs    = 15000;
};
