#pragma once
#include <QObject>
#include <QVariant>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QDateTime>
#include <QJsonObject>
#include <QJsonArray>
#include <QUrlQuery>
#include <QHash>
#include <functional>
#include <memory>
#include <openssl/evp.h>
#include "../../util/KeptLists.h"

class AppCore;

class PlexBackend : public QObject {
    Q_OBJECT
public:
    // The module's settings are read and saved through appCore; without one
    // (the tests) there are none, and none are saved. appRoot is taken as the
    // other modules' backends take it; Plex reads nothing from it.
    explicit PlexBackend(const QString &appRoot, const QString &dataRoot, AppCore *appCore = nullptr,
                         QObject *parent = nullptr);

    // Sync — no HTTP
    Q_INVOKABLE QString  get_auth_state();
    Q_INVOKABLE QString  get_active_user_name();
    Q_INVOKABLE QString  get_active_server_name();
    Q_INVOKABLE QVariantList get_switchable_servers();
    Q_INVOKABLE void     build_stream_url(const QString &ratingKey,
                                          const QString &partKey,
                                          const QString &sessionId);
    // A playback session's identifier, new for each play (the views'
    // sessionId): reusing one lets Plex hand back a stale transcode built
    // with the tracks chosen before. Twelve of A-Z and 0-9.
    Q_INVOKABLE QString  new_session_id() const;
    // An item's stream, as its detail says to play it: a transcode where it
    // must be transcoded (forceTranscode), from 0 so that its whole
    // timeline can be sought (the Player seeks to the resume point itself),
    // with these tracks; else direct play (build_stream_url). Answers with
    // streamUrlReady, at once for direct play, so the view keeps sessionId
    // before it asks.
    Q_INVOKABLE void     start_stream(const QVariantMap &detail, const QString &sessionId,
                                      const QString &audioId, const QString &subtitleId);

    // Auth flow
    // Asks plex.tv for a sign-in code and polls for it: the request's number,
    // for cancel_pin_auth.
    Q_INVOKABLE int  start_pin_auth();
    // The account's users, as kept since the sign-in (usersLoaded). Signed in
    // with none kept (the account didn't come once the code was claimed),
    // they and their servers are asked of plex.tv again: usersLoaded once
    // both are kept, else errorOccurred.
    Q_INVOKABLE void load_users_from_cache();
    // Switch to a profile: serversLoaded or authSuccess once it is the active
    // one, userPinRequired when it needs its PIN, errorOccurred when it could
    // not be. Only the profile asked for last answers.
    // pin is only supplied on a retry, after plex.tv has told us the profile
    // needs one (see userPinRequired). It is never stored.
    Q_INVOKABLE void select_user(const QString &userId, const QString &pin = QString());
    Q_INVOKABLE void reauth_select_user(const QString &userId, const QString &pin = QString());
    // Set when a switch was refused for want of a PIN on a path that has no UI to
    // prompt from (the current_user_id setting); Root.qml drains it on module entry.
    Q_INVOKABLE QString pending_pin_user() const { return m_pendingPinUserId; }
    // The profile chosen given up, its switch under way or its PIN asked for:
    // whoever was active stays.
    Q_INVOKABLE void    cancel_user_switch();
    // The sign-in left: its PIN polled for no longer.
    Q_INVOKABLE void    cancel_pin_auth(int request);
    Q_INVOKABLE void select_server(const QString &machineId);
    Q_INVOKABLE void logout();

    // Browse
    Q_INVOKABLE void load_libraries();
    Q_INVOKABLE void load_continue_watching();
    Q_INVOKABLE void load_section_hubs(const QString &sectionId);
    Q_INVOKABLE void load_items_for_hub(const QString &hubKey);
    Q_INVOKABLE void load_library_all(const QString &sectionId);
    Q_INVOKABLE void load_collections(const QString &sectionId);
    Q_INVOKABLE void load_collection_items(const QString &ratingKey);
    Q_INVOKABLE void load_playlists(const QString &sectionId);
    Q_INVOKABLE void load_playlist_items(const QString &ratingKey);
    Q_INVOKABLE void load_categories(const QString &sectionId);
    Q_INVOKABLE void load_category_items(const QString &sectionId, const QString &filterKey);
    // Folder browsing (Plex's "by folder" library view). folderKey is empty for a
    // section's top level and otherwise the key the server put on the folder row
    // being opened. Emits folderLoaded with a mix of folder rows (type "folder",
    // carrying folderKey) and ordinary media items.
    Q_INVOKABLE void load_folder(const QString &sectionId, const QString &folderKey);
    Q_INVOKABLE void check_section_capabilities(const QString &sectionId);
    Q_INVOKABLE void load_children(const QString &ratingKey);
    // Loads the extras (trailers, deleted scenes, …) attached to an item and
    // emits extrasLoaded with a list of playable details (buildItemDetail shape
    // plus extraTypeLabel). Emits an empty list on failure — extras are an
    // enhancement, so errors must not disturb the detail views' main flows.
    Q_INVOKABLE void load_extras(const QString &ratingKey);
    Q_INVOKABLE void load_on_deck_for(const QString &ratingKey);
    // Resolves the next episode in the same season as currentRatingKey and emits
    // nextEpisodeReady with a full playable detail (same shape as load_item_detail),
    // or an empty map when there is no next episode / on any failure.
    Q_INVOKABLE void load_next_episode(const QString &currentRatingKey);

    // Looks up a show's year by its ratingKey, for naming an NFC card written
    // from an episode: an episode carries only its own air year and Plex sends no
    // grandparentYear, so the show must be fetched. Answers from cache when it
    // can, and emits showYearReady(showRatingKey, year) either way; year is 0
    // when the show has none. Callers should only ask when they will use it.
    Q_INVOKABLE void load_show_year(const QString &showRatingKey);

    // Playback
    Q_INVOKABLE void load_item_detail(const QString &ratingKey);
    // Resolves an NFC card's Plex guid to a playable item detail (same shape as
    // load_item_detail) and emits cardItemReady, or cardError with a message the
    // UI can show verbatim. mode is "shuffle" for a jukebox-style show/season card
    // and empty otherwise; it is ignored for movies and episodes. See the
    // implementation comment for why resolution is a single unscoped guid query.
    Q_INVOKABLE void resolve_card(const QString &guid, const QString &mode);
    // Resolves an NFC card that names a *set* — "plex://collection/<ratingKey>" or
    // "plex://playlist/<ratingKey>" — into the rows it holds, in the same shape the
    // list view passes to expand_queue, and emits cardQueueReady. Errors report
    // through cardError, like resolve_card. Resolution happens at tap time rather
    // than being baked onto the card, so a card follows the set as it changes.
    Q_INVOKABLE void resolve_card_queue(const QString &ref);
    // Next episode for a shuffle card, drawn from a shuffle bag over the card's
    // show/season. Emits nextEpisodeReady (the same signal autoplay already
    // consumes) or an empty map, so the Player advances identically either way.
    Q_INVOKABLE void load_random_episode(const QString &scopeRatingKey);
    // Expands a PLAY ALL / SHUFFLE selection into the ratingKeys it actually
    // plays: leaf items pass straight through, and every show fans out into all
    // of its episodes in season/episode order. Takes the row maps the list view
    // already holds (ratingKey + type) and emits queueReady with the flat list.
    Q_INVOKABLE void expand_queue(const QVariantList &items);
    // Next item of a PLAY ALL / SHUFFLE queue over a playlist or collection.
    // Emits nextEpisodeReady (the same signal autoplay and shuffle cards use), so
    // the Player advances a queue with the machinery it already has.
    Q_INVOKABLE void load_queue_item(const QString &ratingKey);
    Q_INVOKABLE void request_transcode(const QString &ratingKey, const QString &partKey,
                                       const QString &sessionId,
                                       const QString &audioId, const QString &subtitleId,
                                       int offsetMs);
    // Forgets the stream a view asked for and no longer waits for (its launch
    // given up with back): streamUrlReady answers only the last one asked for,
    // so a transcode that answers late can't start in a view that didn't ask.
    // The next item looked for (load_next_episode, load_queue_item,
    // load_random_episode) is forgotten with it, and so is a card looked for
    // (resolve_card, resolve_card_queue).
    Q_INVOKABLE void cancel_stream();
    Q_INVOKABLE void update_timeline(const QString &ratingKey, const QString &partKey,
                                     const QString &state, int timeMs, int durationMs);
    // The track an item plays with, kept by the server. A transcode asked for
    // next (request_transcode) starts once the server has it.
    Q_INVOKABLE void set_audio_stream(const QString &streamId, const QString &partId);
    Q_INVOKABLE void set_subtitle_stream(const QString &streamId, const QString &partId);

    // Live TV — minimal "watch live channels" support (no DVR/recording features).
    // load_live_channels lists the channel lineup of the first available DVR;
    // tune_channel allocates a tuner + HLS transcode session and emits streamUrlReady
    // (a stream like request_transcode's: given up with cancel_stream, it answers
    // no one, and the tuner it took is let go of as the server answers);
    // update_live_timeline keeps that tuner alive (state "playing") or releases it
    // (state "stopped"). The grabbed media key is remembered between calls.
    Q_INVOKABLE void load_live_channels();
    Q_INVOKABLE void tune_channel(const QString &channelId, const QString &sessionId);
    Q_INVOKABLE void update_live_timeline(const QString &state);
    // Stops the live transcode for sessionId and forgets the tuned key, so the
    // server can release the tuner. Called on exit and before a channel change.
    Q_INVOKABLE void stop_live_session(const QString &sessionId);

    // Settings dynamic options
    Q_INVOKABLE void getUsers();
    Q_INVOKABLE void getServers();
    Q_INVOKABLE void getLibraries();
    Q_INVOKABLE void getVideoQualities();
    Q_INVOKABLE void get_resume_playback_options();
    // SIGN IN's value: dynamicOptionsReady("sign_in", [{ id, label }]), the
    // profile signed in as, or [] while no one is.
    Q_INVOKABLE void get_account();
    Q_INVOKABLE void applyCurrentUserSetting();
    Q_INVOKABLE void applyCurrentServerSetting();
    Q_INVOKABLE void reset_device_check();

signals:
    void pinReady(const QString &code, const QString &pinId);
    void authSuccess();
    void usersLoaded(const QVariant &users);
    void serversLoaded(const QVariant &servers);
    // Servers the sign-in hadn't found, kept since: all of the profile's now.
    void serversFound(const QVariant &servers);
    void logoutComplete();
    void authStateChanged();
    void authRevoked();
    // plex.tv refused the user switch until we supply the profile's PIN.
    // wrongPin distinguishes "we haven't asked yet" from "that PIN was wrong".
    void userPinRequired(const QString &userId, bool wrongPin);

    void librariesLoaded(const QVariant &libraries);
    void continueWatchingLoaded(const QVariant &items);
    void hubsLoaded(const QVariant &hubs);
    void itemsLoaded(const QVariant &items);
    void collectionsLoaded(const QVariant &collections);
    void playlistsLoaded(const QVariant &playlists);
    void categoriesLoaded(const QVariant &categories);
    void folderLoaded(const QVariant &items);
    void capabilitiesLoaded(const QVariant &capabilities);

    void itemLoaded(const QVariant &detail);
    void showYearReady(const QString &showRatingKey, int year);
    void streamUrlReady(const QString &url, const QString &plexToken);
    void childrenLoaded(const QVariant &items);
    void extrasLoaded(const QVariant &items);
    void inProgressEpisodeLoaded(const QVariant &item);
    void nextEpisodeReady(const QVariant &detail);
    void queueReady(const QStringList &ratingKeys);
    void cardItemReady(const QVariant &detail);
    void cardQueueReady(const QVariant &items);
    void cardError(const QString &message);

    void liveChannelsLoaded(const QVariant &channels);

    void dynamicOptionsReady(const QString &key, const QVariant &options);

    void errorOccurred(const QString &message);

private:
    friend class MediaServersTest;
    // Auth file I/O
    QJsonObject loadAuth() const;
    bool saveAuth(const QJsonObject &auth) const;
    // plex_auth.json as last read, while the file is as it was then (its
    // time and size): every request asks it for the server and a token, a
    // queue of several hundred seasons several hundred times in one go.
    mutable QJsonObject m_authCache;
    mutable QDateTime   m_authCacheModified;
    mutable qint64      m_authCacheSize = -1;
    mutable bool        m_authCacheValid = false;

    // Plex HTTP helpers
    QNetworkRequest plexRequest(const QUrl &url, const QString &token) const;
    QNetworkReply  *plexGet(const QUrl &url, const QString &token);
    QNetworkReply  *plexPost(const QUrl &url, const QString &token);
    QNetworkReply  *plexPut(const QUrl &url, const QString &token);
    QNetworkReply  *plexDelete(const QUrl &url, const QString &token);

    void requestTranscodeNow(int request, const QString &ratingKey, const QString &partKey,
                             const QString &sessionId, const QString &audioId,
                             const QString &subtitleId, int offsetMs);
    // The universal transcoder's HLS start, a film's (request_transcode) and
    // a live channel's (tune_channel): transcodeQuery() is what both ask,
    // seekable adding a film's seeking; the caller adds its own after it, and
    // startTranscode() sends it. transcodeStreamUrl() is the stream mpv is
    // handed from the server's answer.
    QUrlQuery transcodeQuery(const QString &path, const QString &sessionId, bool seekable) const;
    QNetworkReply *startTranscode(const QUrlQuery &query, const QString &token);
    static QString transcodeStreamUrl(QNetworkReply *reply);

    // Convenience SSL-ignore connect
    void watchCertificate(QNetworkReply *reply);

    // Auth state accessors (read from in-memory / file)
    QString serverUrl() const;
    QString serverToken() const;
    QString accountToken() const;
    QString videoQuality() const;
    QString clientId() const;   // UUID, stored in plex_auth.json

    // Item formatting helpers. Of the item alone, so a list can be read away
    // from the screen's thread (loadList).
    static QVariantMap formatItem(const QJsonObject &m);
    static QVariantList formatItems(const QJsonArray &metadata);
    // The rows of a reply's MediaContainer Metadata: a library's, a
    // collection's or a playlist's items.
    static QVariantList readMetadata(const QByteArray &data);
    // Builds the full playable detail map (streams, selections, transcode flag)
    // from a single /library/metadata Metadata object. Shared by load_item_detail
    // and load_next_episode.
    QVariantMap buildItemDetail(const QJsonObject &meta) const;
    // Returns the server-side file path of a metadata object's first media part,
    // or an empty string when unavailable. Used to detect stacked multi-episode
    // files (several episode entries backed by one physical file).
    static QString mediaFilePath(const QJsonObject &meta);
    static QString msToDisplay(int ms);

    // Expands any season-type items in rawItems into their child episodes, then calls callback.
    // Order is preserved. callback is called synchronously if no seasons are present.
    // complete is false when a season's episodes could not be had: the rows
    // are then short of that season, and are not to be kept or played as
    // the whole show. A season turned away with a 498 is asked for again
    // after the token is refreshed (handle498), as every request is. Once
    // `wanted` says no (the list or the card left), the seasons not asked for
    // yet aren't: callback is told, not complete, for the asker to drop.
    void flattenSeasons(const QVariantList &rawItems,
                        std::function<void(const QVariantList &rows, bool complete)> callback,
                        std::function<bool()> wanted);
    // The seasons of one flattenSeasons call, each one's episodes in its
    // item's slot, and one season's request (flattenSeason).
    struct Flattening;
    void flattenSeason(const std::shared_ptr<Flattening> &flattening, int slot, const QString &ratingKey);

    // A list the list view asked for (Items.qml), told by answer: a library,
    // a hub's or a collection's items, a folder, the hubs, collections,
    // playlists or categories of a library. Each one asked for supersedes the
    // last, the user having moved on: a reply to an older one is dropped, not
    // shown in the view after it. read makes the rows of the reply, away from
    // the screen's thread (a whole library is megabytes of JSON); flatten
    // expands the seasons among them. retry asks again after a token refresh
    // (498). A list given a keep key is kept a while (KeptLists), so going
    // back to it (from a film's detail screen) shows it without asking the
    // server again; a playback ending forgets them all, its watched state
    // having changed. One short of a season whose episodes could not be had
    // is shown but not kept, so the next visit asks for it again.
    void loadList(void (PlexBackend::*answer)(const QVariant &), const QString &keep,
                  const QUrl &url, const QString &failure, std::function<void()> retry,
                  std::function<QVariantList(const QByteArray &)> read, bool flatten);
    KeptLists m_keptLists;
    int m_listRequest = 0;
    // The stream asked for last (request_transcode, build_stream_url,
    // tune_channel): one answering after another was asked for, or after
    // cancel_stream, is dropped.
    int m_streamRequest = 0;
    // The tracks being written (set_audio_stream, set_subtitle_stream), and
    // the transcode that waits for them: the server picks a transcode's
    // tracks from those it has stored, so one asked for before the answer
    // could start with the old ones. Not waited for longer than this, nor
    // when one fails: the video plays all the same.
    static constexpr int kTrackWriteWaitMs = 5000;
    void writeTrack(const QString &kind, const QString &streamId, const QString &partId);
    void trackWritesOver();
    int m_trackWrites = 0;
    QTimer *m_trackWait;
    std::function<void()> m_afterTracks;
    // The next item looked for last, the same way: a queue played again after
    // its player was left mid-lookup starts on its own first item, not on
    // the one the player was waiting for (answerNext()).
    int m_nextRequest = 0;
    void nextEpisodeDetail(int request, const QString &currentRatingKey, const QString &nextKey);
    void answerNext(int request, const QVariantMap &detail);
    void nextFailed(int request, const QNetworkReply *reply);
    // The item's detail and the children asked for last (load_item_detail,
    // load_children): one answering after another was asked for is dropped,
    // so that the item left for another never shows up in its place.
    int m_detailRequest = 0;
    int m_childrenRequest = 0;
    // An item's extras, a library's menu and a show's episode in progress
    // (load_extras, check_section_capabilities, load_on_deck_for), the same
    // way: a show's extras never show on the season opened from it, nor one
    // library's menu, or one show's episode, in another's place.
    int m_extrasRequest = 0;
    int m_capabilitiesRequest = 0;
    int m_onDeckRequest = 0;
    // The queue expanded last (expand_queue), the same way, forgotten with
    // cancel_stream: a set given up on never plays in place of the next.
    int m_queueRequest = 0;
    // The NFC card looked for last (resolve_card, resolve_card_queue), the
    // same way, forgotten with cancel_stream: a card given up, or left for
    // another, answers at none of its steps (cardItemReady, cardQueueReady,
    // cardError), so its item never plays, nor its failure shows, in the
    // next card's place.
    int m_cardRequest = 0;

    // GETs a few at a time, in order: a collection of shows played as a
    // queue asks for every show's episodes at once, and a hub of seasons for
    // every season's, hundreds of requests for a big one.
    // One whose `wanted` says no by its turn (the list, the card, the queue or
    // the draw that asked for it given up) isn't sent: done() is told nullptr.
    void queuedGet(const QUrl &url, std::function<void(QNetworkReply *)> done,
                   std::function<bool()> wanted = {});
    void sendQueuedGets();
    struct QueuedGet { QUrl url; std::function<void(QNetworkReply *)> done; std::function<bool()> wanted; };
    QList<QueuedGet> m_queuedGets;
    int m_queuedGetsSent = 0;

    // NFC card resolution helpers.
    // Every episode under a show or season, in season/episode order, in one
    // request (allLeaves). Empty when it could not be had, or was no longer
    // `wanted` by its turn.
    void fetchEpisodePool(const QString &scopeRatingKey,
                          std::function<void(const QVariantList &)> callback,
                          std::function<bool()> wanted = {});
    // Chooses the episode a show/season card plays in on-deck mode: first
    // in-progress, else first unwatched, else the first episode.
    static QVariantMap pickOnDeckEpisode(const QVariantList &pool);
    // Draws the next ratingKey from the shuffle bag for this scope, rebuilding
    // and reshuffling when the scope changes or the bag runs out.
    QString takeFromShuffleBag(const QString &scopeRatingKey, const QVariantList &pool);
    void emitCardDetail(int request, const QString &ratingKey, bool trackProgress,
                        const QString &scopeRatingKey);
    void emitNextEpisode(int request, const QString &ratingKey);

    // Shuffle-card state. A bag (a shuffled permutation played to exhaustion,
    // then reshuffled) rather than independent random draws: independent draws
    // clump badly over a long session, and shuffle cards report no timeline, so
    // there is no watched state to fall back on for variety. Caching the bag also
    // means a multi-season show costs one pool fetch per cycle, not per episode.
    QString     m_shuffleScope;
    QStringList m_shuffleBag;
    QString     m_lastShuffledKey;

    // showRatingKey -> year, so revisiting a show's episodes costs one lookup.
    // Cleared on a server switch, since ratingKeys are server-local.
    QHash<QString, int> m_showYears;

    // Connection probing
    void probeServers(const QJsonArray &resources, const QJsonArray &known,
                      std::function<void(const QJsonArray &found)> done);
    void probeConnections(const QJsonArray &connections,
                          std::function<void(QString)> callback);
    void probeNext(const QList<QString> &uris, int index,
                   std::function<void(QString)> callback);
    // The active server looked for again where plex.tv now says it is, when
    // it no longer answers at the address kept since the sign-in.
    void probeActiveServer(std::function<void(bool found)> done);

    // Browse implementation (separated so startup check can wrap it)
    void load_libraries_impl(int request);
    // The libraries asked for last (load_libraries): those of a server left
    // for another, or asked for before a profile was chosen, are dropped.
    int m_librariesRequest = 0;

    // User activation — single path for all three switch callers
    bool isAccountOwner(const QString &userId) const;
    static QJsonObject homeUserEntry(const QJsonObject &rawUser);
    QJsonObject cachedUser(const QString &userId) const;
    static QVariantList accessibleServers(const QJsonObject &auth);
    static void withServers(QJsonObject &auth, const QJsonArray &found);
    // Checks the profile's PIN gate (live, not cached) and then switches.
    void activateUser(const QString &userId, const QString &pin,
                      std::function<void(const QVariantList &accessibleServers)> callback);
    void activateUserNow(int request, const QString &userId, const QString &pin,
                         std::function<void(const QVariantList &accessibleServers)> callback);
    bool jwtStale() const;
    void performUserSwitch(int request, const QString &userId, const QString &pin,
                           std::function<void(const QVariantList &accessibleServers)> callback);

    // The switch asked for last (activateUser): one answering after another
    // was asked for, or after cancel_user_switch, is dropped.
    int m_switchRequest = 0;
    // User the current_user_id setting selected but whose switch needs a PIN.
    QString m_pendingPinUserId;

    // PIN auth
    void pollPinTick();
    void fetchUsersAndServers(const QString &token);

    // Logout helpers
    void deleteDeviceThenAuth(const QString &token, std::function<void()> finish);

    // JWT key management
    static QByteArray generateKeyPair(const QString &keyId, QByteArray *pem);  // returns JWK JSON bytes
    bool        savePrivateKey(const QByteArray &pem) const;   // plex_key.pem
    QByteArray  loadPrivateKey() const;                        // plex_key.pem's PEM
    static EVP_PKEY *readPrivateKey(const QByteArray &pem);    // caller must EVP_PKEY_free

    // JWT building + signing
    QString     buildDeviceJwt(EVP_PKEY *key, const QString &keyId,
                                const QString &nonce = {}) const;
    static qint64  jwtExpClaim(const QString &jwt);
    static QString jwtUserIdClaim(const QString &jwt);         // parse user.id from JWT payload

    // Auth lifecycle
    void checkAndRefreshOnStartup(std::function<void()> callback);
    void migrateLegacyToken(std::function<void()> callback);
    // How a refresh of the account's token went. Refused is plex.tv's own
    // word (the device removed from the account), or no key to ask with:
    // only signing in again helps. Unreached, no answer of use (no network,
    // plex.tv failing, one under way already), says nothing of the sign-in.
    enum class Refresh { Renewed, Refused, Unreached };
    void refreshJwt(std::function<void(Refresh result)> callback);
    // why: for Unreached, what the screens say after "can't be reached".
    void finishRefresh(Refresh result, const std::function<void(Refresh)> &callback, const QString &why = {});

    // 498 retry: the request retried once the token is refreshed. It isn't,
    // the view that waits is told (errorOccurred, authRevoked), or failed is
    // called in its place: a request no view waits for, or one with an answer
    // of its own for a failure.
    void handle498(std::function<void()> retryOp, std::function<void()> failed = {});
    struct PendingRetry { std::function<void()> retry, failed; };
    QList<PendingRetry> m_pendingRetries;    // met with a 498 while a refresh runs
    void askLibraryChoices(bool renew);

    // The module's settings (modules.<id> in config.json, through AppCore)
    // and the server every request goes to
    QJsonValue plexSetting(const QString &key) const;
    void savePlexSetting(const QString &key, const QJsonValue &value);
    void profileNotSwitched(const QString &why = QStringLiteral("COULD NOT SWITCH PROFILE: PLEX DID NOT ANSWER"));
    void setActiveServer(const QString &uri, const QString &machineId);

    // HTTP helper — POST with JSON body
    QNetworkReply* plexPostJson(const QUrl &url, const QString &token, const QByteArray &body);

    QString m_dataRoot;
    AppCore *m_appCore = nullptr;
    QNetworkAccessManager *m_nam;
    QTimer *m_pollTimer;
    QString m_pendingPinId;
    int     m_pinRequest = 0;    // start_pin_auth's count: an answer to an earlier one is dropped
    // The sign-in under way's key and its ID: plex_key.pem's and
    // plex_auth.json's once its code is claimed, and no sooner.
    QByteArray m_pinKey;
    QString    m_pinKeyId;
    QString m_clientId;          // cached after first load
    bool    m_refreshInFlight  = false;
    bool    m_deviceVerified   = false; // set after first successful plex.tv check per session
    bool    m_serverAuthRetried = false; // guards the one-shot token re-fetch on a PMS 401
    bool    m_serverProbeRetried = false; // guards the one-shot probe for a server that doesn't answer

    // Live TV session state. m_liveDvrId is cached from the last load_live_channels.
    // The rest are set by tune_channel and drive the timeline keep-alive that stops
    // Plex from reaping the DVR grab (which would 404 the stream after a few
    // minutes): m_liveTimelineKey is the grabbed live-session key, m_liveRatingKey
    // and m_liveDurationMs identify the airing, m_liveSessionId ties the timeline to
    // the transcode session, and m_liveStartedMs gives the keep-alive an advancing
    // playback time.
    QString m_liveDvrId;
    QString m_liveTimelineKey;
    QString m_liveRatingKey;
    QString m_liveSessionId;
    int     m_liveDurationMs = 0;
    qint64  m_liveStartedMs  = 0;
    // A live session's timeline, by what its tune gave, and its transcode
    // stopped: the session playing (update_live_timeline, stop_live_session),
    // and a channel tuned for a player that left before the server answered,
    // which the player's own stop came too early to let go of.
    void reportLiveTimeline(const QString &state, const QString &key, const QString &ratingKey,
                            const QString &sessionId, int durationMs, qint64 timeMs);
    void stopLiveTranscode(const QString &sessionId);
};
