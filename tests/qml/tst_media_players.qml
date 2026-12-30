import QtQuick
import QtTest
import Components
import OSDOS.Testing
import "../../views/Components/Hover.js" as Hover

// The media server modules' players, detail screens and routers (Plex,
// Jellyfin, Emby: modules/*/views/Player.qml, Item.qml, Root.qml) against
// stand-ins for their backends and for MpvController: a stream that won't
// come (a failed fallback transcode, autoplay's next episode) and back while
// waiting for one lead back to the detail screen, not a black screen with no
// mpv to take a key; a detail screen plays only the stream it asked for; a
// launch given up drops its stream; signing out leaves no view signed out of
// for back to return to, and prompts no card, whose views say so instead.
// A card's playback writes no track to Plex as an item's own.
// Plex's users page says it is loading while its users are asked for, or
// why they didn't come. A video that fails says why (PlaybackNotice), with
// RETRY, mpv itself missing without the transcode no transcode would mend.
// Jellyfin's and Emby's sign-in screens take their fields on the on-screen
// keyboard (its signs, SHOW, the mouse), and their Continue Watching and
// Next Up put the cursor back on the item left; the A–Z list the media
// servers' lists are (LetterList), on its own; and Plex's list, each kind of
// it, its letters and its rows. A list takes a backend's error for its own
// only while it waits for its rows. And Local Files' player: a remote's
// channel or page keys step through the folder's films. A video behind the
// menus, chosen again, is taken back where it is (takeBack); back before
// a video's first picture keeps where it was to start.
// A playlist's page (Playlists) keeps its cursor on the video moved up or
// down, and on the place of one taken off.
// The sign-in pages keep an error as long as Qt's own inside the page.
// The players that go back without a notice when their video fails (Plex's
// Extras, and YouTube's, the NFC Reader's and Playlists' once the picture
// has shown) have MpvController log it; Plex's live channels and Ambient
// Mode's player say why, with RETRY. Every player sends mpv the same keys,
// through one table (views/Components/MpvKeys.js), and asks where to start
// the same way (ChoiceOverlay), as the Scripts module asks Run script?.
StandInRoot {
    id: root
    // White on black in every layout, and the frame's colours in force
    // whenever it is up.
    primaryColor: schemeInk
    surfaceColor: schemePaper
    cursorColor: primaryColor
    cursorInk: surfaceColor
    monitorInk: monitorFramed
    // The loading screen without the tape's effects.
    loadingEffect: false
    property int saversDismissed: 0
    function dismissScreenSaver() { saversDismissed++ }

    // What the views asked of their router: views over the one shown, back,
    // and leaving the module at once (leaveModule).
    property var navigations: []
    property var replaced: []
    property var replacedParams: ({})
    property int backs: 0
    property int leaves: 0

    // The module's router, as a view reads it.
    QtObject {
        id: moduleRoot
        property string moduleId: "com.osdos.plex"
        property string moduleName: "Plex"
        property string moduleIcon: ""
        function leaveModule() { root.leaves++ }
        // A page that names a setting opens it (ModuleRouter's).
        property var settingsOpened: []
        function openSettings(key) { settingsOpened = settingsOpened.concat([key]) }
    }

    // WeatherBackend as its setup screen reads it, and its display
    // (Weather.qml): the weather once it has come, and the other places
    // (Other Locations) once theirs has.
    QtObject {
        id: weatherBackend
        function location_file_path() { return "/data/weather_location.txt" }
        property bool hasData: false
        property bool hasOtherLocations: false
        property var current: ({ condition: "SUNNY", temperature: "20°C", humidity: "40%", dewPoint: "6°C",
                                 pressure: "1015 hPa", wind: "N 5", visibility: "10 km" })
        property string locationName: "Home"
        property var forecast: []
        property var almanac: ({})
        property var otherLocations: []
        property string tempUnitLabel: "°C"
        property int utcOffsetSeconds: 0
        property string musicProblem: ""
        signal dataChanged()
        signal locationError(string reason)
        property int starts: 0
        function start() { starts++ }
        function stop() {}
        function startMusic() {}
        function stopMusic() {}
        function toggleMusic() {}
    }
    // The screen saver's clock, which Weather's display holds off.
    QtObject {
        id: idleTracker
        property bool viewActive: false
        function resetActivity() {}
    }

    // AppCore: the module's settings.
    QtObject {
        id: appCore
        property var settings: ({})
        function get_setting(moduleId, key) { return settings[key] }
        function get_settings() {
            var modules = {}
            modules[moduleRoot.moduleId] = settings
            return { modules: modules }
        }
        function get_module_info(id) { return { name: moduleRoot.moduleName, icon: "" } }
        property var modulesOn: []
        function is_module_enabled(id) { return modulesOn.indexOf(id) >= 0 }
        // The video's menu (PlayerMenu): the module's rows, none unless a
        // test gives some.
        property var schema: []
        function get_module_settings_schema(id) { return schema }
        function invoke_module_action(id, slot) {}
        function save_setting(id, key, value) {}
        signal dynamicOptionsReady(string moduleId, string key, var items)
        // The lists a module keeps (RECENTLY WATCHED).
        property var lists: ({})
        function add_to_list(moduleId, list, entry, max) {
            var l = lists
            l[list] = (l[list] || []).concat([entry])
            lists = l
            return true
        }
        function get_list(moduleId, list) { return lists[list] || [] }
        function list_contains(moduleId, list, path) {
            return get_list(moduleId, list).some(function(e) { return e.path === path })
        }
    }

    // LocalFilesBackend as its player uses it: a folder's entries, which
    // files are images or playlists, and the positions saved.
    QtObject {
        id: localFilesBackend
        property var folder: []          // /films' entries
        property var positions: ({})     // path → { pos, plPos }
        signal dynamicOptionsReady(string key, var options)
        signal drivesChanged(var gone)
        // The folder read on the app's thread (entries()), counted, and in
        // the background (requestEntries(), undefined until it is in).
        property int synced: 0
        property var asked: []
        property bool pending: false
        function entries(path) { synced++; return path === "/films" ? folder : [] }
        function mediaRoot() { return "/films" }
        function clearDirectoryCache() {}
        function requestEntries(path) {
            asked.push(path)  // no change told: the tree asks from its bindings
            return pending ? undefined : (path === "/films" ? folder : [])
        }
        // Shuffle Playback and Auto Show Subtitles as the backend reads them
        // (storage_search tests the backend's own): the old On/Off form,
        // true or false, as the choice it is now; a value that is no choice
        // as the first.
        function shufflePlaybackChoice(value) {
            return value === true ? "yes" : value === false ? "no"
                 : ["ask", "yes", "no"].indexOf(value) >= 0 ? value : "ask"
        }
        function autoSubtitlesChoice(value) {
            return value === true ? "on" : value === false ? "forced"
                 : ["forced", "on", "off"].indexOf(value) >= 0 ? value : "forced"
        }
        function isImage(path) { return /\.(jpg|png)$/.test(path) }
        function isPlaylist(path) { return /\.m3u$/.test(path) }
        function playlistContainsImages(path) { return false }
        function getSavedPosition(path) { return positions[path] || {} }
        function savePosition(path, pos, plPos) {
            var p = positions
            p[path] = { pos: pos, plPos: plPos }
            positions = p
        }
        function clearPosition(path) {
            var p = positions
            delete p[path]
            positions = p
        }
    }

    // MpvController: what was started (each file and where from, in
    // seconds) and the keys sent to mpv.
    QtObject {
        id: mpvController
        property int position: 0
        property int duration: 0
        property bool videoActive: false
        property bool background: false
        // Why the last session failed (MpvController's lastError).
        property string lastError: ""
        property string lastErrorDetail: ""
        property bool playerFailed: false
        property int loads: 0
        property var urls: []
        property var starts: []
        // The subtitles each was started with: -2 none, -1 forced only, 0 any.
        property var subTracks: []
        // The subtitle languages each was started with, mpv's --slang.
        property var subLangs: []
        // The subtitle files each was handed, and the arguments added for it.
        property var subFiles: []
        property var extraArgs: []
        // The playlist's video each was started at (-1 its first).
        property var playlistStarts: []
        property var shuffles: []
        property var loops: []
        property var keys: []
        signal pictureShown()
        signal playbackEnded(int finalPositionMs, int finalDurationMs, string reason)
        signal playlistPosChanged(int pos)
        signal playerMenuRequested()
        signal skipRequested()
        signal subtitleCycleRequested()
        signal audioCycleRequested()
        // MpvController's: one request, its fields at their defaults where
        // left out.
        function loadAndPlay(request) {
            loads++
            urls = urls.concat([request.url])
            starts = starts.concat([request.startSeconds || 0])
            subTracks = subTracks.concat([request.subTrack !== undefined ? request.subTrack : -1])
            subLangs = subLangs.concat([request.subLangs || []])
            subFiles = subFiles.concat([request.subFiles || []])
            extraArgs = extraArgs.concat([request.extraArgs || []])
            playlistStarts = playlistStarts.concat([request.playlistStart !== undefined ? request.playlistStart : -1])
            shuffles = shuffles.concat([!!request.shuffle])
            loops = loops.concat([!!request.loop])
        }
        function noteSession(note) {}
        // The session behind the menus taken back where it is, if there is
        // one (background), counted.
        property int takeBacks: 0
        function takeBack() { takeBacks++; return background }
        // The failures a player had written to the log (logFailure): which
        // player, what it played, and why where the player said.
        property var failures: []
        function logFailure(player, playing, why) { failures = failures.concat([[player, playing, why || ""]]) }
        function closePlayerMenu() {}
        function setVideoProperty(name, value) {}
        function sendKey(key) { keys = keys.concat([key]) }
        function releaseKeys() {}
        function stop() {}
        function seekTo(ms) {}
        function clearOsdPrompt() {}
        function showOsdSkipPrompt() {}
    }

    // PlexBackend as the views use it: build_stream_url answers at once, as
    // the backend does; request_transcode, later, with streamUrlReady.
    QtObject {
        id: plexBackend
        property int cancels: 0
        property int transcodes: 0
        property int nextAsks: 0
        property int cardAsks: 0
        property int queueAsks: 0
        property string authState: "authed"
        signal streamUrlReady(string url, string plexToken)
        signal errorOccurred(string message)
        signal nextEpisodeReady(var detail)
        signal itemLoaded(var detail)
        signal extrasLoaded(var items)
        signal showYearReady(string showRatingKey, int year)
        signal authRevoked()
        signal logoutComplete()
        signal librariesLoaded(var libraries)
        signal userPinRequired(string userId, bool wrongPin)
        signal pinReady(string code, string pinId)
        signal authSuccess()
        signal usersLoaded(var users)
        signal serversLoaded(var servers)
        signal serversFound(var servers)
        signal cardItemReady(var detail)
        signal cardQueueReady(var items)
        signal cardError(string message)
        signal queueReady(var ratingKeys)
        function cancel_stream() { cancels++ }
        function resolve_card(ref, mode) { cardAsks++ }
        function resolve_card_queue(ref) { cardAsks++ }
        function expand_queue(items) { queueAsks++ }
        property string transcodeSession: ""
        function request_transcode(ratingKey, partKey, sessionId) { transcodes++; transcodeSession = sessionId }
        function build_stream_url(ratingKey, partKey, sessionId) { streamUrlReady("http://plex/" + ratingKey, "token") }
        // The backend's: a transcode where the detail must be transcoded,
        // else direct play.
        function start_stream(detail, sessionId, audioId, subtitleId) {
            if (detail.forceTranscode)
                request_transcode(detail.ratingKey, detail.partKey, sessionId, audioId, subtitleId, 0)
            else
                build_stream_url(detail.ratingKey, detail.partKey, sessionId)
        }
        property int sessions: 0
        function new_session_id() { return "SESSION" + (++sessions) }
        // The timelines reported: [ratingKey, state, time].
        property var timelines: []
        function update_timeline(ratingKey, partKey, state, timeMs, durationMs) {
            timelines = timelines.concat([[ratingKey, state, timeMs]])
        }
        // The next videos looked for: ["next", "queue" or "random", key].
        property var lookups: []
        function load_next_episode(ratingKey) { nextAsks++; lookups = lookups.concat([["next", ratingKey]]) }
        function load_queue_item(ratingKey) { lookups = lookups.concat([["queue", ratingKey]]) }
        function load_random_episode(scope) { lookups = lookups.concat([["random", scope]]) }
        // The tracks written to the server as an item's own: [kind, stream, part].
        property var trackWrites: []
        function set_audio_stream(streamId, partId) { trackWrites = trackWrites.concat([["audio", streamId, partId]]) }
        function set_subtitle_stream(streamId, partId) { trackWrites = trackWrites.concat([["subtitle", streamId, partId]]) }
        // The items' pages (Item.qml) asked for, answered by the test.
        property var detailAsks: []
        function load_item_detail(ratingKey) { detailAsks = detailAsks.concat([ratingKey]) }
        function load_extras(ratingKey) {}
        function load_show_year(ratingKey) {}
        // A show's page: its seasons, and what PLAY looks for.
        signal childrenLoaded(var items)
        signal inProgressEpisodeLoaded(var episode)
        property var childrenAsks: []
        function load_children(ratingKey) { childrenAsks = childrenAsks.concat([ratingKey]) }
        property int onDeckAsks: 0
        function load_on_deck_for(ratingKey) { onDeckAsks++ }
        function reset_device_check() {}
        function get_auth_state() { return authState }
        function pending_pin_user() { return "" }
        // The users asked for: answered by the test (usersLoaded).
        property int userAsks: 0
        function load_users_from_cache() { userAsks++ }
        // The profiles switched to ([id, pin]), answered by the test, and the
        // switches given up.
        property var userSwitches: []
        property int switchCancels: 0
        function select_user(userId, pin) { userSwitches = userSwitches.concat([[userId, pin || ""]]) }
        function reauth_select_user(userId, pin) { select_user(userId, pin) }
        function cancel_user_switch() { switchCancels++ }
        property int pinStarts: 0
        function start_pin_auth() { pinStarts++; return pinStarts }
        function cancel_pin_auth(request) {}
        function get_active_server_name() { return "Server" }
        function get_active_user_name() { return "User" }
        property var switchable: []
        property var serverSelects: []
        function select_server(machineId) { serverSelects = serverSelects.concat([machineId]) }
        function get_switchable_servers() { return switchable }
        function load_libraries() {}
        // A live channel: tuned, its tuner let go of, its timeline kept.
        property int tunes: 0
        function tune_channel(channelId, sessionId) { tunes++ }
        property int liveStops: 0
        function stop_live_session(sessionId) { liveStops++ }
        function update_live_timeline(state) {}
        // The lists a list view asks for (Items.qml), answered by the test.
        property var listAsks: []
        function asked(what) { listAsks = listAsks.concat([what]) }
        signal itemsLoaded(var items)
        signal continueWatchingLoaded(var items)
        signal hubsLoaded(var hubs)
        signal collectionsLoaded(var collections)
        signal playlistsLoaded(var playlists)
        signal categoriesLoaded(var categories)
        signal folderLoaded(var items)
        function load_library_all(sectionId) { asked("library_all " + sectionId) }
        function load_items_for_hub(hubKey) { asked("hub " + hubKey) }
        function load_section_hubs(sectionId) { asked("hubs " + sectionId) }
        function load_collections(sectionId) { asked("collections " + sectionId) }
        function load_collection_items(ratingKey) { asked("collection " + ratingKey) }
        function load_playlists(sectionId) { asked("playlists " + sectionId) }
        function load_playlist_items(ratingKey) { asked("playlist " + ratingKey) }
        function load_categories(sectionId) { asked("categories " + sectionId) }
        function load_category_items(sectionId, key) { asked("category " + sectionId + " " + key) }
        function load_folder(sectionId, folderKey) { asked("folder " + sectionId + " " + folderKey) }
        function load_continue_watching() { asked("continue watching") }
    }

    // YouTubeBackend, NfcReaderBackend and AmbientModeBackend as their
    // players use them.
    QtObject {
        id: youtubeBackend
        // Where the video was left: { pos }.
        property var saved: ({})
        // yt-dlp's update is waited for.
        property bool updating: false
        // Its tree's folders as Add Videos asks for them (null while one is
        // on its way), and why one didn't come.
        property var folders: ({})
        property string problem: ""
        signal listingReady(string path)
        function entries(path, preview) {
            return folders[path] === null ? undefined : folders[path] || []
        }
        function playbackArgs(settings) { return [] }
        // The ADVANCED settings as the backend reads them, each at its
        // manifest default until set.
        function playbackSettings() {
            function setting(key, fallback) {
                var value = appCore.get_setting("com.osdos.youtube", key)
                return (value === undefined || value === null || value === "") ? fallback : String(value)
            }
            return { resolution: setting("playback_resolution", "480p"), codec: setting("video_codec", "H.264"),
                     maxFrameRate: setting("max_frame_rate", "Any"), audioLanguage: setting("audio_language", "original"),
                     subtitles: setting("subtitles", "Off"), subtitleLanguage: setting("subtitle_language", "-"),
                     speed: setting("playback_speed", "1x") }
        }
        function getSavedPosition(videoId) { return saved }
        function savePosition(videoId, pos, title, channelName) {}
        function isInWatchLater(videoId) { return false }
    }
    QtObject {
        id: nfcReaderBackend
        // Where the card's video was left: { pos, plPos }.
        property var saved: ({})
        // Auto Show Subtitles as the backend reads it (nfc_cards tests the
        // backend's own): true, its old On, is On; false, or nothing, Forced
        // Only.
        function autoSubtitlesChoice(value) {
            return value === true ? "on" : (typeof value === "string" && value !== "") ? value : "forced"
        }
        function ytdlFormatForResolution(resolution) { return "best" }
        function getSavedPosition(path) { return saved }
        // The places saved: [pos, plPos].
        property var saves: []
        function savePosition(path, pos, plPos) { saves = saves.concat([[pos, plPos]]) }
        function clearPosition(path) {}
        function resetAfterPlayback() {}
        // The reader as the NFC screen (Items.qml) shows it.
        property bool readerConnected: false
        property string readerName: ""
        property string readerProblem: ""
        property bool pcscAvailable: false
        property string cardState: "none"
        property string cardUid: ""
        property string videoTitle: ""
        signal playbackRequested(string videoPath)
        signal cardHandoffRequested(string moduleId, string ref, string mode)
    }
    QtObject {
        id: ambientModeBackend
        property int audioStarts: 0
        property int audioStops: 0
        function startAudio(paths, shuffle) { audioStarts++ }
        function stopAudio() { audioStops++ }
        // Its picker's files (Items.qml).
        property var videos: []
        property var audios: []
        function getVideoFiles() { return videos }
        function getAudioFiles() { return audios }
        function mediaRoot() { return "/media/Ambient Mode" }
    }

    // ScriptsBackend as the Scripts module's list uses it: one script that
    // asks before it runs (its sidecar's confirm = yes), one that doesn't.
    QtObject {
        id: scriptsBackend
        // A folder with none in it.
        property bool none: false
        function getScripts() {
            return none ? [] : [{ basename: "backup.sh", name: "Backup", mode: "console", confirm: true, favorite: false },
                    { basename: "hello.sh", name: "Hello", mode: "console", confirm: false, favorite: false }]
        }
        // ► asked for, and saved or not (a folder that can't be written).
        property int favoriteAsks: 0
        function setFavorite(basename, favorite) { favoriteAsks++; return false }
        function scriptsFolder() { return "/home/pi/Scripts" }
        // A run (Console.qml, Takeover.qml): started, and over as a test says.
        property var runs: []
        property bool scriptRunning: false
        property bool scriptBusy: false
        property bool scriptDraining: false
        property string consoleOutput: ""
        property string ended: ""
        signal scriptFinished(int exitCode, string reason)
        function modeFor(basename) { return basename === "game.sh" ? "takeover" : "console" }
        function nameFor(basename) { return basename }
        function confirmFor(basename) { return false }
        function runScript(basename) {
            runs = runs.concat([basename])
            ended = ""
            scriptRunning = scriptBusy = true
            return true
        }
        function stopScript() { finish(15, "stopped", "STOPPED") }
        function lastError() { return "" }
        function wasDowngraded() { return false }
        function lastEnding() { return ended }
        function finish(code, reason, ending) {
            ended = ending
            scriptRunning = scriptBusy = false
            scriptFinished(code, reason)
        }
    }

    // JellyfinBackend and EmbyBackend (the same) as the views use them:
    // get_playback_url answers later, with streamUrlReady.
    component ServerBackend: QtObject {
        property int cancels: 0
        property int asks: 0
        property bool forced: false
        property int nextAsks: 0
        property int stops: 0
        // The sign-ins asked for: [kind, ...what they were given].
        property var signIns: []
        signal authStateChanged()
        signal quickConnectCodeReady(string code, string secret)
        signal quickConnectFailed(string message)
        signal quickConnectApproved()
        signal connectServersReady(var servers)
        signal connectFailed(string message)
        function get_auth_state() { return "none" }
        function quick_connect_initiate(url) { signIns = signIns.concat([["quick", url]]) }
        function quick_connect_poll(secret) {}
        function quick_connect_authenticate(secret) {}
        function quick_connect_cancel() {}
        function authenticate(url, user, password) { signIns = signIns.concat([["direct", url, user, password]]) }
        function connect_authenticate(user, password) { signIns = signIns.concat([["connect", user, password]]) }
        signal streamUrlReady(string url, string playMethod, bool subtitlesBeside)
        signal errorOccurred(string message)
        signal nextEpisodeReady(var detail)
        signal segmentsReady(string itemId, var segments)
        signal itemLoaded(var detail)
        // What a page asked the server for: ["detail", item], ["seasons",
        // show], ["episodes", show, season], ["nextUp", show].
        property var loads: []
        // An item's page (Item.qml): its detail, answered by the test with
        // itemLoaded, and the server's track languages, never answered.
        function load_item_detail(itemId) { loads = loads.concat([["detail", itemId]]) }
        // A show's page (ItemShow.qml) and a season's (ItemSeason.qml),
        // answered by the test.
        signal seasonsLoaded(var items)
        signal episodesLoaded(var items)
        signal seriesNextUpReady(var detail)
        function load_seasons(seriesId) { loads = loads.concat([["seasons", seriesId]]) }
        function load_episodes(seriesId, seasonId) { loads = loads.concat([["episodes", seriesId, seasonId]]) }
        function load_series_next_up(seriesId) { loads = loads.concat([["nextUp", seriesId]]) }
        function load_server_preferences() {}
        signal serverLanguagePreferencesReady(string audioLang, string subLang, string subMode)
        function cancel_playback_url() { cancels++ }
        // The stream asked for last: the item, its source, the audio and
        // subtitle streams (-1 for none) and whether a transcode is forced.
        property var lastAsk: []
        function get_playback_url(itemId, mediaSourceId, audioIndex, subtitleIndex, forceTranscode) {
            asks++
            forced = !!forceTranscode
            lastAsk = [itemId, mediaSourceId, audioIndex, subtitleIndex, forceTranscode === true]
        }
        function get_access_token() { return "" }
        function load_next_episode(itemId) { nextAsks++ }
        // Reported stopped: how many, and where the last was ([item, ms]).
        property var lastStop: []
        function report_playback_stopped(itemId, mediaSourceId, ticks) { stops++; lastStop = [itemId, ticks / 10000] }
        function update_playback_progress() {}
        // The tracks kept as the user's own choice ([kind, language]), which
        // lead over the server's preference (its audio's language, of a user
        // who has one) as the backend's do.
        property var remembered: []
        function remember(kind, streams, index) {
            remembered = remembered.concat([[kind, index >= 0 ? streams[index].language : "off"]])
        }
        function remember_audio(streams, index) { remember("audio", streams, index) }
        function remember_subtitle(streams, index) { remember("subtitle", streams, index) }
        function get_last_audio_lang_idx() { return -1 }
        function get_last_sub_lang_idx() { return -1 }
        function fetchSegments(itemId) {}
        // The home screen's libraries (Libraries.qml), answered by the test.
        signal librariesLoaded(var libraries)
        function has_auth() { return true }
        function get_server_name() { return "Server" }
        function get_user_name() { return "User" }
        function load_libraries() {}
        // The lists a list view asks for (Items.qml), answered by the test.
        signal itemsLoaded(var items)
        signal folderChildrenLoaded(var items)
        signal boxsetChildrenLoaded(var items)
        signal continueWatchingLoaded(var items)
        signal upNextLoaded(var items)
        function load_continue_watching() {}
        function load_up_next() {}
        function load_items(parentId, includeTypes, sortBy) {}
        function load_boxset_children(parentId) {}
    }
    ServerBackend { id: jellyfinBackend }
    ServerBackend { id: embyBackend }

    // PlaylistsBackend as its player uses it: a list, the m3u written for
    // it, and where it stopped; and as its page does: its videos moved and
    // taken off, the page told.
    QtObject {
        id: playlistsBackend
        property string kind: "online"
        property var items: [{ id: "v1" }, { id: "v2" }]
        signal playlistsChanged()
        signal downloadProgress(string key, int percent)
        function playlist(id) { return { id: id, name: "Night", kind: kind, items: items } }
        // The module's first page (Playlists.qml): the playlists there are,
        // and one made there.
        property var lists: []
        function playlists() { return lists }
        function createPlaylist(name, kind) {
            var id = "p" + (lists.length + 1)
            lists = lists.concat([{ id: id, name: name, kind: kind, count: 0, ready: 0 }])
            return id
        }
        function downloadFolder() { return "/media/Playlists" }
        function supports(module) { return true }
        // A server's folders (Add Videos), none in by itself.
        property var failedListings: []
        signal serverListingReady(string moduleId, string parentId)
        function serverListing(moduleId, parentId, under, preview) {
            return failedListings.indexOf(moduleId + "|" + parentId) >= 0 ? [] : undefined
        }
        function serverListingFailed(moduleId, parentId) {
            return failedListings.indexOf(moduleId + "|" + parentId) >= 0
        }
        function forgetListings() {}
        function addEntry(playlistId, module, entry) { return { ok: true, title: entry.title } }
        function indexOfItem(itemId) {
            for (var i = 0; i < items.length; i++) {
                if (items[i].id === itemId)
                    return i
            }
            return -1
        }
        // As the backend does: past either end, nothing moves and no one is told.
        function moveItem(playlistId, itemId, delta) {
            var from = indexOfItem(itemId), to = from + delta
            if (from < 0 || to < 0 || to >= items.length)
                return
            var list = items.slice()
            list.splice(to, 0, list.splice(from, 1)[0])
            items = list
            playlistsChanged()
        }
        function removeItem(playlistId, itemId) {
            items = items.filter(function(item) { return item.id !== itemId })
            playlistsChanged()
        }
        // Where the list stopped last time.
        property int resumeIndex: 0
        property int resumeMs: 0
        // The videos that can't play, left out of the m3u as the backend
        // does.
        property var unplayable: []
        // A picture among them.
        property bool images: false
        // The videos' states prepare() finds otherwise, their files looked at.
        property var foundStates: ({})
        function prepare(id, fromItemId) {
            items = items.map(function(item) {
                return foundStates[item.id] ? Object.assign({}, item, { state: foundStates[item.id] }) : item
            })
            var from = fromItemId === "" || unplayable.indexOf(fromItemId) >= 0 ? -1 : indexOfItem(fromItemId)
            return { file: "/data/" + id + ".m3u", count: 2 - unplayable.length, youtube: false, images: images,
                     startIndex: from, resumeIndex: resumeIndex, resumeMs: resumeMs }
        }
        function savedPositionMs(id) { return 0 }
        // The places saved: [plPos, ms].
        property var saves: []
        function savePosition(id, plPos, ms) { saves = saves.concat([[plPos, ms]]) }
        function clearPosition(id) {}
    }

    Loader {
        id: loader
        anchors.fill: parent
        focus: true
    }
    Connections {
        target: loader.item
        ignoreUnknownSignals: true
        function onGoBack() { root.backs++ }
        function onReplaceWith(path, params) { root.replaced = root.replaced.concat([path]) }
        function onReplaceCurrent(path, params) { root.replaced = root.replaced.concat([path]); root.replacedParams = params }
        function onNavigateTo(path, params, listState) {
            root.navigations = root.navigations.concat([{ path: path, params: params, listState: listState }])
        }
    }

    Component {
        id: pointerUnderTest
        MousePointer { visible: false }
    }

    TestCase {
        name: "MediaPlayers"
        when: windowShown

        function init() {
            root.menuLayout = "Standard"
            moduleRoot.moduleName = "Plex"
            root.chrome.basePath = []
            root.navigations = []
            root.replaced = []
            moduleRoot.settingsOpened = []
            root.backs = 0
            root.leaves = 0
            mpvController.videoActive = false
            mpvController.background = false
            mpvController.takeBacks = 0
            root.videoBehind = false
            root.takeBackNote = ({})
            appCore.settings = {}
            appCore.modulesOn = []
            appCore.schema = []
            TypedFields.clear()
            appCore.lists = {}
            root.hints = root.keyboardHints
            mpvController.loads = 0
            mpvController.urls = []
            mpvController.starts = []
            mpvController.subTracks = []
            mpvController.subLangs = []
            mpvController.subFiles = []
            mpvController.extraArgs = []
            mpvController.playlistStarts = []
            mpvController.shuffles = []
            mpvController.loops = []
            mpvController.position = 0
            mpvController.keys = []
            mpvController.lastError = ""
            mpvController.lastErrorDetail = ""
            mpvController.playerFailed = false
            mpvController.failures = []
            localFilesBackend.folder = []
            localFilesBackend.positions = {}
            plexBackend.cancels = 0
            plexBackend.transcodes = 0
            plexBackend.nextAsks = 0
            plexBackend.cardAsks = 0
            plexBackend.queueAsks = 0
            plexBackend.userAsks = 0
            plexBackend.userSwitches = []
            plexBackend.switchCancels = 0
            plexBackend.authState = "authed"
            plexBackend.pinStarts = 0
            plexBackend.tunes = 0
            plexBackend.liveStops = 0
            plexBackend.timelines = []
            plexBackend.trackWrites = []
            plexBackend.detailAsks = []
            plexBackend.lookups = []
            plexBackend.switchable = []
            plexBackend.serverSelects = []
            plexBackend.childrenAsks = []
            ambientModeBackend.audioStarts = 0
            ambientModeBackend.audioStops = 0
            ambientModeBackend.videos = []
            ambientModeBackend.audios = []
            scriptsBackend.none = false
            scriptsBackend.runs = []
            scriptsBackend.scriptRunning = scriptsBackend.scriptBusy = false
            root.leavingBarred = false
            root.saversDismissed = 0
            weatherBackend.starts = 0
            playlistsBackend.kind = "online"
            playlistsBackend.items = [{ id: "v1" }, { id: "v2" }]
            playlistsBackend.lists = []
            playlistsBackend.resumeIndex = 0
            playlistsBackend.resumeMs = 0
            playlistsBackend.saves = []
            playlistsBackend.unplayable = []
            playlistsBackend.images = false
            playlistsBackend.foundStates = {}
            youtubeBackend.saved = {}
            youtubeBackend.updating = false
            youtubeBackend.folders = {}
            youtubeBackend.problem = ""
            playlistsBackend.failedListings = []
            nfcReaderBackend.saved = {}
            nfcReaderBackend.saves = []
            nfcReaderBackend.readerConnected = false
            nfcReaderBackend.readerName = ""
            nfcReaderBackend.readerProblem = ""
            nfcReaderBackend.cardState = "none"
            weatherBackend.hasData = false
            weatherBackend.hasOtherLocations = false
            for (var backend of [jellyfinBackend, embyBackend]) {
                backend.cancels = 0
                backend.asks = 0
                backend.nextAsks = 0
                backend.stops = 0
                backend.lastStop = []
                backend.signIns = []
                backend.lastAsk = []
                backend.remembered = []
            }
        }

        function cleanup() {
            loader.source = ""
        }

        function open(module, view, params) {
            moduleRoot.moduleId = "com.osdos." + module
            loader.setSource(Qt.resolvedUrl("../../modules/" + module + "/views/" + view), { navParams: params })
            verify(loader.item !== null, "loaded " + module + "/" + view)
            loader.item.forceActiveFocus()
            return loader.item
        }

        function openPlexPlayer() {
            return open("plex", "Player.qml", { streamUrl: "http://plex/10", plexToken: "token",
                                                ratingKey: "10", partKey: "/library/parts/10",
                                                title: "Episode 1" })
        }

        // The player's loading screen (LoadingScreen), wherever it lies.
        function tapeOf(item) {
            for (var i = 0; i < item.children.length; i++) {
                var child = item.children[i]
                if (child.startMs !== undefined && child.durationMs !== undefined)
                    return child
                var found = tapeOf(child)
                if (found)
                    return found
            }
            return null
        }

        // The view's notice of a video that failed (PlaybackNotice).
        function noticeOf(item) {
            for (var i = 0; i < item.children.length; i++) {
                if (item.children[i].showMpv !== undefined)
                    return item.children[i]
            }
            return null
        }

        // The player's question before its video starts (ChoiceOverlay).
        function promptOf(item) {
            for (var i = 0; i < item.children.length; i++) {
                if (item.children[i].choiceIndex !== undefined && item.children[i].step !== undefined)
                    return item.children[i]
            }
            return null
        }

        // Direct play fails, and the transcode it falls back to fails too:
        // why, the stream dropped, RETRY asking for it again, and back from it
        // to the detail screen.
        function test_plexFallbackFailureSaysWhy() {
            var player = openPlexPlayer()
            compare(mpvController.loads, 1)
            mpvController.playbackEnded(0, 0, "failed")
            compare(plexBackend.transcodes, 1)
            verify(player.waiting)
            plexBackend.errorOccurred("TRANSCODE FAILED: Host unreachable")
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.reason, "The server could not stream it")
            compare(notice.detail, "TRANSCODE FAILED: Host unreachable")
            verify(!player.waiting)
            compare(plexBackend.cancels, 1)
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            compare(plexBackend.transcodes, 2)
            verify(player.waiting)
            compare(root.backs, 0)
            plexBackend.errorOccurred("TRANSCODE FAILED: Host unreachable")
            verify(notice.visible)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.loads, 1)
        }

        // The network gone as a PLAY ALL goes on, a shuffle draws, or
        // autoplay looks for the next episode: said, and RETRY asks for the
        // same one again, a queue not a step further. Found, but its stream
        // refused, that is asked for again, and plays from the beginning. An
        // item the server has nothing of is passed over, without a word.
        function test_plexNextVideoIsAskedForAgain_data() {
            return [{ tag: "queue", params: { queue: ["1", "2", "3"], queueIndex: 0, allowAutoplay: false },
                      ask: ["queue", "2"] },
                    { tag: "shuffle", params: { shuffleScope: "show", trackProgress: false }, ask: ["random", "show"] },
                    { tag: "autoplay", params: {}, ask: ["next", "1"] }]
        }
        function test_plexNextVideoIsAskedForAgain(data) {
            appCore.settings = { autoplay_next_episode: true }
            var player = open("plex", "Player.qml", Object.assign({
                streamUrl: "http://plex/1", plexToken: "token", ratingKey: "1", partKey: "/library/parts/1",
                title: "One" }, data.params))
            mpvController.playbackEnded(60000, 60000, "eof")
            compare(plexBackend.lookups, [data.ask])
            var reported = plexBackend.timelines
            for (var i = 2; i < 4; i++) {
                plexBackend.errorOccurred("LOAD NEXT VIDEO FAILED: Host unreachable")
                var notice = noticeOf(player)
                verify(notice.visible && notice.canRetry)
                compare(notice.reason, "The next video could not be started")
                compare(notice.detail, "LOAD NEXT VIDEO FAILED: Host unreachable")
                keyClick(Qt.Key_Return)
                verify(!notice.visible)
                verify(tapeOf(player).visible)
                compare(plexBackend.lookups.length, i)
                compare(plexBackend.lookups[i - 1], data.ask)
            }
            plexBackend.nextEpisodeReady({ ratingKey: "2", partKey: "/library/parts/2", title: "Two", viewOffset: 9000,
                                           forceTranscode: true, audioStreams: [], subtitleStreams: [] })
            compare(plexBackend.transcodes, 1)
            var refusedIn = plexBackend.transcodeSession
            plexBackend.errorOccurred("TRANSCODE FAILED: Host unreachable")
            keyClick(Qt.Key_Return)
            compare(plexBackend.lookups.length, 3)
            compare(plexBackend.transcodes, 2)
            verify(plexBackend.transcodeSession !== refusedIn)
            // Nothing of a video that never played is reported.
            compare(plexBackend.timelines, reported)
            plexBackend.streamUrlReady("http://plex/2", "token")
            compare(mpvController.urls, ["http://plex/1", "http://plex/2"])
            compare(mpvController.starts, [0, 0])
            mpvController.playbackEnded(3000, 60000, "stopped")
            compare(plexBackend.timelines.length, reported.length + (data.tag === "shuffle" ? 0 : 1))
            compare(root.backs, 1)

            if (data.tag !== "queue")
                return
            plexBackend.lookups = []
            player = open("plex", "Player.qml", Object.assign({ streamUrl: "http://plex/1", ratingKey: "1" }, data.params))
            mpvController.playbackEnded(60000, 60000, "eof")
            plexBackend.nextEpisodeReady({})
            compare(plexBackend.lookups, [["queue", "2"], ["queue", "3"]])
            verify(!noticeOf(player).visible)
        }

        // The same as a PLAY ALL starts: RETRY goes on from the item it was
        // at, not from a set made and shuffled again. Once nothing of the set
        // could be played, it makes it again.
        function test_plexQueueStartKeepsItsPlace() {
            var page = open("plex", "QueuePlay.qml", { queueItems: [{ ratingKey: "s", type: "show" }], title: "Set" })
            compare(plexBackend.queueAsks, 1)
            plexBackend.queueReady(["1", "2"])
            plexBackend.nextEpisodeReady({})
            plexBackend.errorOccurred("LOAD NEXT VIDEO FAILED: Host unreachable")
            compare(page.errorMessage, "LOAD NEXT VIDEO FAILED: Host unreachable")
            keyClick(Qt.Key_Return)
            compare(page.errorMessage, "")
            compare(plexBackend.queueAsks, 1)
            compare(plexBackend.lookups, [["queue", "1"], ["queue", "2"], ["queue", "2"]])
            plexBackend.nextEpisodeReady({})
            compare(page.errorMessage, "COULD NOT LOAD THIS ITEM")
            keyClick(Qt.Key_Return)
            compare(plexBackend.queueAsks, 2)
        }

        // Back while the fallback is on its way: the player leaves, nothing
        // is sent to an mpv that isn't there, and the stream is dropped.
        function test_plexBackWhileWaiting() {
            openPlexPlayer()
            mpvController.playbackEnded(0, 0, "failed")
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.keys.length, 0)
            compare(plexBackend.cancels, 1)
        }

        // Autoplay's next episode can't be transcoded: said so, and back
        // from it, not a black screen.
        function test_plexNextEpisodeFailureGoesBack() {
            appCore.settings = { autoplay_next_episode: true }
            var player = openPlexPlayer()
            player.playbackStarted = true
            verify(!tapeOf(player).visible)
            mpvController.playbackEnded(60000, 60000, "eof")
            compare(plexBackend.nextAsks, 1)
            // The loading screen while the next episode is looked for, not
            // the black under it.
            verify(tapeOf(player).visible)
            plexBackend.nextEpisodeReady({ ratingKey: "11", partKey: "/library/parts/11", title: "Episode 2",
                                           forceTranscode: true, audioStreams: [], subtitleStreams: [] })
            compare(plexBackend.transcodes, 1)
            plexBackend.errorOccurred("TRANSCODE FAILED: Internal Server Error")
            compare(noticeOf(player).reason, "The next video could not be started")
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.loads, 1)
        }

        // A video that failed, or a wait given up, is reported stopped to
        // Plex once, so the server keeps no session playing: at the item's
        // resume point where no position was reached, a stop at 0 wiping it.
        // The transcode a failed direct play falls back to failing, or left
        // while it comes; a transcode that plays and fails (reported again
        // once RETRY has played it); the player gone with its video not
        // reported. A next episode never started reports nothing.
        function test_plexFailureReportsStopped_data() {
            return [{ tag: "fallback fails", how: "fallback fails" },
                    { tag: "back while the fallback comes", how: "back" },
                    { tag: "transcode fails", how: "transcode fails" },
                    { tag: "player gone", how: "gone" },
                    { tag: "next episode never started", how: "next" }]
        }
        function test_plexFailureReportsStopped(data) {
            appCore.settings = { resume_playback: "always", autoplay_next_episode: true }
            var player = open("plex", "Player.qml", { streamUrl: "http://plex/10", plexToken: "token",
                                                      ratingKey: "10", partKey: "/library/parts/10",
                                                      title: "Episode 1", viewOffset: 5000 })
            compare(mpvController.loads, 1)
            var stopped = [["10", "stopped", 5000]]
            if (data.how === "gone") {
                loader.source = ""
                compare(plexBackend.timelines, stopped)
                return
            }
            if (data.how === "next") {
                mpvController.playbackEnded(60000, 60000, "eof")
                stopped = [["10", "stopped", 60000]]
                compare(plexBackend.timelines, stopped)
                plexBackend.nextEpisodeReady({ ratingKey: "11", partKey: "/library/parts/11", title: "Episode 2",
                                               forceTranscode: true, audioStreams: [], subtitleStreams: [] })
                plexBackend.errorOccurred("TRANSCODE FAILED: Internal Server Error")
                keyClick(Qt.Key_Escape)
                compare(root.backs, 1)
                loader.source = ""
                compare(plexBackend.timelines, stopped)
                return
            }
            mpvController.playbackEnded(0, 0, "failed")
            verify(player.waiting)
            compare(plexBackend.timelines, [])
            if (data.how === "back") {
                keyClick(Qt.Key_Escape)
                compare(root.backs, 1)
            } else if (data.how === "fallback fails") {
                plexBackend.errorOccurred("TRANSCODE FAILED: Host unreachable")
                verify(noticeOf(player).visible)
            } else {
                plexBackend.streamUrlReady("http://plex/transcode", "token")
                compare(mpvController.loads, 2)
                compare(plexBackend.timelines, [])
                mpvController.playbackEnded(0, 0, "failed")
                verify(noticeOf(player).visible)
                compare(plexBackend.timelines, stopped)
                // RETRY: the session reported stopped is over, so a new
                // transcode is asked for, nothing reported until it plays.
                var ended = plexBackend.transcodeSession
                keyClick(Qt.Key_Return)
                compare(plexBackend.transcodes, 2)
                verify(plexBackend.transcodeSession !== "" && plexBackend.transcodeSession !== ended)
                compare(mpvController.loads, 2)
                compare(plexBackend.timelines, stopped)
                plexBackend.streamUrlReady("http://plex/transcode/2", "token")
                compare(mpvController.loads, 3)
                compare(mpvController.urls[2], "http://plex/transcode/2")
                compare(mpvController.starts[2], 5)
                mpvController.playbackEnded(0, 0, "failed")
                stopped = stopped.concat(stopped)
                // Given up while the new one comes: stopped was said already.
                keyClick(Qt.Key_Return)
                keyClick(Qt.Key_Escape)
                compare(root.backs, 1)
            }
            compare(plexBackend.timelines, stopped)
            loader.source = ""
            compare(plexBackend.timelines, stopped)
        }

        // mpv itself failed (not installed): no transcode, which wouldn't
        // mend it, but why and how to install it; RETRY plays it again where
        // it was started, and back from a second failure leaves (Plex,
        // Jellyfin, Emby, Local Files).
        function test_mpvMissingSaysWhy_data() {
            return [{ tag: "plex", module: "plex" }, { tag: "jellyfin", module: "jellyfin" },
                    { tag: "emby", module: "emby" }, { tag: "local_files", module: "local_files" }]
        }
        function test_mpvMissingSaysWhy(data) {
            var player = data.module === "plex" ? openPlexPlayer()
                       : data.module === "local_files" ? open("local_files", "Player.qml", { filePath: "/films/B.mkv", title: "B.mkv" })
                       : openJellyfinPlayer(data.module)
            compare(mpvController.loads, 1)
            mpvController.playerFailed = true
            mpvController.lastError = "mpv is not installed"
            mpvController.lastErrorDetail = "On Raspberry Pi OS: sudo apt install mpv"
            mpvController.playbackEnded(0, 0, "failed")
            compare(plexBackend.transcodes, 0)
            compare(jellyfinBackend.asks + embyBackend.asks, 0)
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.reason, "mpv is not installed")
            compare(notice.detail, "On Raspberry Pi OS: sudo apt install mpv")
            verify(notice.canRetry)
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            verify(!notice.visible)
            compare(mpvController.loads, 2)
            mpvController.playbackEnded(0, 0, "failed")
            verify(notice.visible)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.loads, 2)
        }

        // A transcode that fails as a direct play's fallback: why, in mpv's
        // own words, reported stopped as a failed playback.
        function test_serverTranscodeFailureSaysWhy() {
            var player = openJellyfinPlayer("jellyfin")
            mpvController.playbackEnded(0, 0, "failed")
            compare(jellyfinBackend.asks, 1)
            jellyfinBackend.streamUrlReady("http://server/videos/e1/master.m3u8", "Transcode", false)
            compare(mpvController.loads, 2)
            var stops = jellyfinBackend.stops
            mpvController.lastError = "mpv could not play it"
            mpvController.lastErrorDetail = "[ffmpeg] http: HTTP error 500 Internal Server Error"
            mpvController.playbackEnded(0, 0, "failed")
            compare(jellyfinBackend.asks, 1)
            compare(jellyfinBackend.stops, stops + 1)
            var notice = noticeOf(player)
            compare(notice.reason, "mpv could not play it")
            compare(notice.detail, "[ffmpeg] http: HTTP error 500 Internal Server Error")
            // RETRY: a new transcode, that session being over, and the server
            // told which one stopped as it stops in its turn.
            keyClick(Qt.Key_Return)
            compare(jellyfinBackend.asks, 2)
            verify(jellyfinBackend.forced)
            compare(mpvController.loads, 2)
            jellyfinBackend.streamUrlReady("http://server/videos/e1/master.m3u8?PlaySessionId=2", "Transcode", false)
            compare(mpvController.urls[2], "http://server/videos/e1/master.m3u8?PlaySessionId=2")
            mpvController.playbackEnded(0, 0, "stopped")
            compare(jellyfinBackend.stops, stops + 2)
        }

        // While a video plays, nothing is waited for: an error elsewhere
        // leaves the player as it is, and back goes to mpv.
        function test_plexPlayingKeepsKeysForMpv() {
            openPlexPlayer()
            plexBackend.errorOccurred("LOAD HUBS FAILED: timeout")
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(mpvController.keys, ["ESC"])
            compare(root.backs, 0)
        }

        function openPlexDetail() {
            var detail = open("plex", "Item.qml", { item: { ratingKey: "10", type: "movie", title: "FILM" } })
            plexBackend.itemLoaded({ ratingKey: "10", partKey: "/library/parts/10", title: "FILM",
                                     forceTranscode: true, audioStreams: [], subtitleStreams: [] })
            verify(detail.detail !== null)
            return detail
        }

        // A stream the detail screen didn't ask for (an extra's, given up,
        // answering late) doesn't start a player with the film's details.
        function test_plexDetailPlaysOnlyItsStream() {
            openPlexDetail()
            plexBackend.streamUrlReady("http://plex/trailer", "token")
            compare(root.navigations.length, 0)
            keyClick(Qt.Key_Return)
            compare(plexBackend.transcodes, 1)
            plexBackend.streamUrlReady("http://plex/film", "token")
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Player.qml")
            compare(root.navigations[0].params.streamUrl, "http://plex/film")
        }

        // A track's language, as the servers' details give it.
        function track(id, language) {
            return { id: String(id), language: language, displayTitle: language }
        }

        // Jellyfin and Emby keep a track for the next item only as the
        // user's own choice: a film without the preferred language, opened,
        // played or left, keeps nothing, so the preference still leads on
        // the next one; the one kind of track the user changed is kept, not
        // the other. A next episode's tracks are no choice either; one
        // switched to during a transcode is.
        function test_mediaServerKeepsOnlyChosenTracks_data() {
            return [{ tag: "jellyfin", module: "jellyfin" }, { tag: "emby", module: "emby" }]
        }
        function test_mediaServerKeepsOnlyChosenTracks(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var film = { itemId: "f1", title: "Film", audioStreams: [track(1, "eng"), track(2, "fra")],
                         subtitleStreams: [track(3, "eng"), track(4, "spa")] }
            var opened = function() {
                var page = open(data.module, "Item.qml", { item: { itemId: "f1", title: "Film" } })
                backend.itemLoaded(film)
                backend.serverLanguagePreferencesReady("jpn", "", "Default")
                return page
            }
            opened()
            keyClick(Qt.Key_Escape)
            loader.source = ""
            opened()
            keyClick(Qt.Key_Return)
            loader.source = ""
            compare(backend.remembered, [])

            // Subtitles changed: they alone; then Off, a choice too.
            opened()
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Escape)
            verify(backend.remembered.length > 0)
            for (var kept of backend.remembered)
                compare(kept, ["subtitle", "spa"])
            loader.source = ""
            backend.remembered = []
            opened()
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            loader.source = ""
            compare(backend.remembered, [["audio", "fra"]])

            // The player: the next episode keeps nothing, a track switched to does.
            backend.remembered = []
            appCore.settings = { autoplay_next_episode: true }
            open(data.module, "Player.qml", Object.assign({ streamUrl: "http://server/f1" }, film))
            mpvController.playbackEnded(60000, 60000, "eof")
            backend.nextEpisodeReady(Object.assign({}, film, { itemId: "f2", audioStreams: [track(5, "eng")] }))
            compare(backend.remembered, [])
            backend.streamUrlReady("http://server/f2", "Transcode", false)
            mpvController.subtitleCycleRequested()
            mpvController.playbackEnded(1000, 60000, "stopped")
            compare(backend.remembered, [["subtitle", "eng"]])
        }

        // Autoplay's next episodes keep the languages the first was started
        // with over an episode that lacks them: it plays its first audio
        // track without subtitles, and the one after it, which has them
        // again, plays in them. On Plex the episode without them has no
        // track written to the server as its own either; one with them does.
        // Subtitles off is a choice like the others, and stays off.
        function test_carriedLanguagesOutlastAnEpisodeWithoutThem_data() {
            return [{ tag: "plex", module: "plex" }, { tag: "jellyfin", module: "jellyfin" },
                    { tag: "emby", module: "emby" }]
        }
        function test_carriedLanguagesOutlastAnEpisodeWithoutThem(data) {
            appCore.settings = { autoplay_next_episode: true }
            var plex = data.module === "plex"
            var backend = plex ? plexBackend : data.module === "emby" ? embyBackend : jellyfinBackend
            var off = plex ? [track("0", "")] : []
            var episode = function(n, audio, subtitles) {
                return { ratingKey: "e" + n, partKey: "/library/parts/" + n, partId: "p" + n, itemId: "e" + n,
                         mediaSourceId: "e" + n, title: "E" + n,
                         audioStreams: audio.map(function(l, i) { return track(n + "0" + i, l) }),
                         subtitleStreams: off.concat(subtitles.map(function(l, i) { return track(n + "1" + i, l) })) }
            }
            var playing = function(player) {
                var sub = player.subtitleStreams[player.subtitleIdx]
                return [player.audioStreams[player.audioIdx].language, sub && sub.language ? sub.language : "off"]
            }
            var next = function(detail) {
                mpvController.playbackEnded(60000, 60000, "eof")
                backend.nextEpisodeReady(detail)
                if (!plex)
                    backend.streamUrlReady("http://server/" + detail.itemId, "DirectPlay", true)
            }
            var first = episode(1, ["eng", "jpn"], ["spa", "eng"])
            var player = open(data.module, "Player.qml", Object.assign({
                streamUrl: "http://server/e1", plexToken: "token",
                selectedAudioId: "101", selectedSubtitleId: "111" }, first))
            compare(playing(player), ["jpn", "eng"])
            next(episode(2, ["ger"], ["spa"]))
            compare(playing(player), ["ger", "off"])
            compare(plexBackend.trackWrites, [])
            next(episode(3, ["eng", "jpn"], ["spa", "eng"]))
            compare(playing(player), ["jpn", "eng"])
            compare(plexBackend.trackWrites, plex ? [["audio", "301", "p3"], ["subtitle", "311", "p3"]] : [])
            compare(mpvController.loads, 3)

            // One of the two lacking: the other is carried all the same.
            plexBackend.trackWrites = []
            next(episode(4, ["eng", "jpn"], []))
            compare(playing(player), ["jpn", "off"])
            compare(plexBackend.trackWrites, plex ? [["audio", "401", "p4"]] : [])

            // A track switched to during a transcode (Jellyfin and Emby) is
            // carried from there on, and leaves the other kind's as it was.
            if (!plex) {
                mpvController.playbackEnded(60000, 60000, "eof")
                backend.nextEpisodeReady(episode(5, ["eng", "jpn"], ["spa"]))
                backend.streamUrlReady("http://server/e5", "Transcode", false)
                compare(playing(player), ["jpn", "off"])
                mpvController.audioCycleRequested()
                mpvController.playbackEnded(1000, 60000, "stopped")
                backend.streamUrlReady("http://server/e5", "Transcode", false)
                compare(playing(player), ["eng", "off"])
                next(episode(6, ["jpn", "eng"], ["spa", "eng"]))
                compare(playing(player), ["eng", "eng"])
            }

            // Off stays off.
            loader.source = ""
            plexBackend.trackWrites = []
            player = open(data.module, "Player.qml", Object.assign({
                streamUrl: "http://server/e1", plexToken: "token", selectedAudioId: "100",
                selectedSubtitleId: plex ? "0" : "" }, first))
            next(episode(2, ["eng"], ["eng"]))
            compare(playing(player), ["eng", "off"])
            compare(plexBackend.trackWrites, plex ? [["audio", "200", "p2"], ["subtitle", "0", "p2"]] : [])
        }

        // A next episode watched in part before, left before its first
        // picture: it starts from the beginning, and is reported stopped at
        // its own resume point, not at 0, which would wipe it. So are a
        // queue's items, the first one too, started at 0 as they all are.
        function test_autoplayedEpisodeKeepsItsResumePoint_data() {
            return [{ tag: "plex", module: "plex" }, { tag: "jellyfin", module: "jellyfin" },
                    { tag: "emby", module: "emby" }, { tag: "plex queue", module: "plex", queue: true }]
        }
        function test_autoplayedEpisodeKeepsItsResumePoint(data) {
            appCore.settings = { autoplay_next_episode: true, resume_playback: "always" }
            var plex = data.module === "plex"
            var backend = plex ? plexBackend : data.module === "emby" ? embyBackend : jellyfinBackend
            var episode = function(n, resume) {
                return { ratingKey: "e" + n, partKey: "/library/parts/" + n, itemId: "e" + n, title: "E" + n,
                         viewOffset: resume, duration: 2700000 }
            }
            var stoppedAt = function() {
                if (!plex)
                    return backend.lastStop
                var last = plexBackend.timelines[plexBackend.timelines.length - 1]
                return [last[0], last[2]]
            }
            if (data.queue) {
                open("plex", "QueuePlay.qml", { queueItems: [{ ratingKey: "e1", type: "episode" }] })
                plexBackend.queueReady(["e1", "e2"])
                plexBackend.nextEpisodeReady(episode(1, 600000))
                compare(root.replaced, ["Player.qml"])
                open("plex", "Player.qml", root.replacedParams)
                compare(mpvController.starts, [0])
                loader.source = ""
                compare(stoppedAt(), ["e1", 600000])
                mpvController.starts = []
                open("plex", "Player.qml", root.replacedParams)
            } else {
                open(data.module, "Player.qml", Object.assign({ streamUrl: "http://server/e1" }, episode(1, 0)))
            }
            mpvController.playbackEnded(2700000, 2700000, "eof")
            backend.nextEpisodeReady(episode(2, 900000))
            if (!plex)
                backend.streamUrlReady("http://server/e2", "DirectPlay", true)
            compare(mpvController.starts, [0, 0])
            mpvController.playbackEnded(0, 0, "stopped")
            compare(stoppedAt(), ["e2", 900000])
        }

        // Back from Jellyfin's and Emby's player: the page of the item it was
        // opened from has the tracks it had, and that of an episode autoplay
        // went on to, whose tracks are in another order, those it played with.
        function test_mediaServerBackShowsTheTracksPlayed_data() {
            return [{ tag: "jellyfin", module: "jellyfin" }, { tag: "emby", module: "emby" }]
        }
        function test_mediaServerBackShowsTheTracksPlayed(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            appCore.settings = { autoplay_next_episode: true }
            var e1 = { itemId: "e1", title: "E1", audioStreams: [track(1, "eng"), track(2, "jpn")],
                       subtitleStreams: [track(3, "eng"), track(4, "spa")] }
            var e2 = { itemId: "e2", title: "E2", audioStreams: [track(1, "jpn"), track(2, "eng")],
                       subtitleStreams: [track(3, "spa"), track(4, "eng")] }
            var router = open(data.module, "Root.qml", {})
            var view = function() { return router.currentView }
            router.navigateToView("Item.qml", { item: { itemId: "e1", title: "E1" } })
            backend.itemLoaded(e1)
            view().forceActiveFocus()
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            var shown = function() {
                var page = view()
                return [page.detail.itemId, page.detail.audioStreams[page.audioIdx].language,
                        page.subtitleIdx > 0 ? page.detail.subtitleStreams[page.subtitleIdx - 1].language : "off"]
            }
            compare(shown(), ["e1", "jpn", "spa"])
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            var play = function(url) {
                keyClick(Qt.Key_Return)
                backend.streamUrlReady(url, "DirectPlay", true)
                verify(view().streamUrl !== undefined, "the player")
                view().forceActiveFocus()
            }
            play("http://server/e1")
            mpvController.playbackEnded(1000, 60000, "stopped")
            backend.itemLoaded(e1)
            compare(shown(), ["e1", "jpn", "spa"])

            view().forceActiveFocus()
            play("http://server/e1")
            mpvController.playbackEnded(60000, 60000, "eof")
            backend.nextEpisodeReady(e2)
            backend.streamUrlReady("http://server/e2", "DirectPlay", true)
            mpvController.playbackEnded(1000, 60000, "stopped")
            backend.itemLoaded(e2)
            backend.serverLanguagePreferencesReady("eng", "", "Default")
            compare(shown(), ["e2", "jpn", "spa"])

            // The tracks changed on that page are its own from then on.
            view().forceActiveFocus()
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Up)
            play("http://server/e2")
            mpvController.playbackEnded(1000, 60000, "stopped")
            backend.itemLoaded(e2)
            compare(shown(), ["e2", "eng", "spa"])
        }

        // The server refuses the stream PLAY asked for: why, and back from
        // it to the details, which have the keys again.
        function test_plexDetailRefusedStreamSaysWhy() {
            var detail = openPlexDetail()
            keyClick(Qt.Key_Return)
            verify(detail.isLaunching)
            plexBackend.errorOccurred("TRANSCODE FAILED: Forbidden")
            verify(!detail.isLaunching)
            var notice = noticeOf(detail)
            verify(notice.visible)
            compare(notice.detail, "TRANSCODE FAILED: Forbidden")
            keyClick(Qt.Key_Escape)
            verify(!notice.visible)
            compare(root.backs, 0)
            verify(detail.activeFocus)
            keyClick(Qt.Key_Return)
            compare(plexBackend.transcodes, 2)
        }

        // Back while the film's transcode is on its way gives it up.
        function test_plexBackWhileLaunchingCancels() {
            var detail = openPlexDetail()
            keyClick(Qt.Key_Return)
            verify(detail.isLaunching)
            keyClick(Qt.Key_Escape)
            compare(plexBackend.cancels, 1)
            compare(root.backs, 1)
        }

        // Back while a card's item is looked for, or a PLAY ALL's queue is
        // made: the launch is given up, its stream and the item it looked for
        // dropped as they come, and back to where it was started from.
        function test_plexBackWhileCardOrQueueLaunches() {
            var card = open("plex", "CardPlay.qml", { cardRef: "plex://movie/abc", authState: "authed" })
            compare(plexBackend.cardAsks, 1)
            verify(card.launching)
            keyClick(Qt.Key_Escape)
            compare(plexBackend.cancels, 1)
            compare(root.backs, 1)
            verify(!card.launching)
            loader.source = ""
            var queue = open("plex", "QueuePlay.qml", { queueItems: [{ ratingKey: "1", type: "movie" }] })
            compare(plexBackend.queueAsks, 1)
            verify(queue.launching)
            keyClick(Qt.Key_Escape)
            compare(plexBackend.cancels, 2)
            compare(root.backs, 2)
            verify(!queue.launching)
        }

        // Signed out from under a view (its token revoked): PinAuth, and back
        // from it leaves the module rather than returning to the view.
        function test_plexRevokedLeavesNothingToReturnTo() {
            appCore.settings = { auto_sign_in: true }
            var router = open("plex", "Root.qml", {})
            tryVerify(function() { return String(router.children[0].source).indexOf("Libraries.qml") >= 0 })
            plexBackend.authRevoked()
            tryVerify(function() { return String(router.children[0].source).indexOf("PinAuth.qml") >= 0 })
            compare(router.navStack.length, 0)
            router.children[0].item.forceActiveFocus()
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            verify(String(router.children[0].source).indexOf("PinAuth.qml") >= 0)
        }

        // A profile's PIN asked for on the way in (the users, auto sign-in
        // off) gives way to the library in its place, and so does the PIN
        // the library asks for again: back from the library returns to the
        // users, never to the PIN, and back from there leaves the module.
        function test_plexPinGivesWayInPlace() {
            appCore.settings = { auto_sign_in: false }
            var router = open("plex", "Root.qml", {})
            var shown = function() { return String(router.children[0].source) }
            verify(shown().indexOf("UserSelect.qml") >= 0, shown())
            plexBackend.userPinRequired("7", false)
            verify(shown().indexOf("ProfilePin.qml") >= 0, shown())
            plexBackend.authSuccess()
            verify(shown().indexOf("Libraries.qml") >= 0, shown())
            plexBackend.userPinRequired("7", false)
            verify(shown().indexOf("ProfilePin.qml") >= 0, shown())
            plexBackend.authSuccess()
            verify(shown().indexOf("Libraries.qml") >= 0, shown())
            router.children[0].item.forceActiveFocus()
            keyClick(Qt.Key_Escape)
            verify(shown().indexOf("UserSelect.qml") >= 0, shown())
            compare(root.backs, 0)
            router.children[0].item.forceActiveFocus()
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The users page of a sign-in left without its account (the code
        // claimed, plex.tv a moment away): the backend is asked for the
        // users, and the page says it is loading until they come, or why
        // they didn't; never an empty page with nothing said. Users handed
        // to the page (the sign-in's own) are shown at once.
        function test_plexUsersPageWaitsForTheAccount() {
            var page = open("plex", "UserSelect.qml", {})
            var said = function() {
                return shownTexts(page).map(function(t) { return t.text }).join("|")
            }
            compare(plexBackend.userAsks, 1)
            verify(said().indexOf("LOADING...") >= 0, said())
            plexBackend.errorOccurred("FAILED TO LOAD ACCOUNT: Connection refused")
            verify(said().indexOf("LOADING...") < 0, said())
            verify(said().indexOf("FAILED TO LOAD ACCOUNT: Connection refused") >= 0, said())
            loader.source = ""
            page = open("plex", "UserSelect.qml", {})
            verify(said().indexOf("LOADING...") >= 0, said())
            plexBackend.usersLoaded([{ id: "1", title: "OWNER" }])
            tryVerify(function() { return said().indexOf("OWNER") >= 0 }, 1000, said())
            verify(said().indexOf("LOADING...") < 0, said())
            loader.source = ""
            page = open("plex", "UserSelect.qml", { users: [{ id: "1", title: "OWNER" }] })
            compare(plexBackend.userAsks, 2)
            verify(said().indexOf("LOADING...") < 0, said())
        }

        // A profile chosen on the users page: the page says who is switched
        // to and takes no other choice until plex.tv has answered; a failure
        // says why, and the page takes a choice again. The page left, back or
        // any other way, gives the switch up; done, or its PIN asked for, it
        // is not given up as the page goes.
        function test_plexUsersPageWhileSwitching() {
            var users = [{ id: "1", title: "ANN" }, { id: "2", title: "BOB" }]
            var page = open("plex", "UserSelect.qml", { reauth: true, users: users })
            var said = function() {
                return shownTexts(page).map(function(t) { return t.text }).join("|")
            }
            keyClick(Qt.Key_Down)
            verify(said().indexOf("Switching") < 0, said())
            keyClick(Qt.Key_Return)
            compare(plexBackend.userSwitches, [["2", ""]])
            verify(said().indexOf("Switching to BOB...") >= 0, said())
            verify(said().indexOf("NAVIGATE") < 0, said())
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            compare(plexBackend.userSwitches.length, 1)
            plexBackend.errorOccurred("COULD NOT SWITCH PROFILE: PLEX DID NOT ANSWER")
            verify(said().indexOf("Switching") < 0, said())
            verify(said().indexOf("COULD NOT SWITCH PROFILE") >= 0, said())
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            compare(plexBackend.userSwitches, [["2", ""], ["1", ""]])
            verify(said().indexOf("COULD NOT SWITCH PROFILE") < 0, said())
            compare(plexBackend.switchCancels, 0)
            keyClick(Qt.Key_Escape)
            compare(plexBackend.switchCancels, 1)
            compare(root.backs, 1)
            loader.source = ""
            compare(plexBackend.switchCancels, 1)

            // Left with no back (a card on the reader), and left once done.
            page = open("plex", "UserSelect.qml", { reauth: true, users: users })
            keyClick(Qt.Key_Return)
            loader.source = ""
            compare(plexBackend.switchCancels, 2)
            for (var done of ["authSuccess", "userPinRequired"]) {
                page = open("plex", "UserSelect.qml", { reauth: true, users: users })
                keyClick(Qt.Key_Return)
                if (done === "authSuccess")
                    plexBackend.authSuccess()
                else
                    plexBackend.userPinRequired("1", false)
                loader.source = ""
                compare(plexBackend.switchCancels, 2, done)
            }
        }

        // The PIN page left while its PIN is checked gives the switch up,
        // by back or any other way; one that let the profile in doesn't.
        function test_plexPinPageLeftWhileChecking() {
            var params = { userId: "7", title: "CAT", reauth: true }
            var page = open("plex", "ProfilePin.qml", params)
            keyClick(Qt.Key_Return)
            compare(plexBackend.userSwitches, [["7", "0000"]])
            verify(page.submitting)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(plexBackend.switchCancels, 1)
            loader.source = ""
            compare(plexBackend.switchCancels, 1)
            page = open("plex", "ProfilePin.qml", params)
            keyClick(Qt.Key_Return)
            loader.source = ""
            compare(plexBackend.switchCancels, 2)
            page = open("plex", "ProfilePin.qml", params)
            keyClick(Qt.Key_Return)
            plexBackend.authSuccess()
            loader.source = ""
            compare(plexBackend.switchCancels, 2)
        }

        // A card never prompts: signed out (the token refused and not
        // renewed, or a sign-out) as a card's item is looked for, its player
        // waits for a stream, or a card's set is made, no PinAuth comes; the
        // view says so, and back from it returns to the card reader.
        function test_plexCardSignedOutSaysSo_data() {
            return [{ tag: "revoked, card", signal: "authRevoked", view: "card" },
                    { tag: "signed out, card", signal: "logoutComplete", view: "card" },
                    { tag: "revoked, player", signal: "authRevoked", view: "player" },
                    { tag: "revoked, set", signal: "authRevoked", view: "set" }]
        }
        function test_plexCardSignedOutSaysSo(data) {
            var ref = data.view === "set" ? "plex://collection/7" : "plex://movie/abc"
            var router = open("plex", "Root.qml", { cardRef: ref })
            var shown = function() { return String(router.children[0].source) }
            verify(shown().indexOf("CardPlay.qml") >= 0)
            compare(plexBackend.cardAsks, 1)
            var expected = "CardPlay.qml"
            if (data.view === "player") {
                plexBackend.cardItemReady({ ratingKey: "10", partKey: "/library/parts/10", title: "Film",
                                            audioStreams: [], subtitleStreams: [] })
                verify(shown().indexOf("Player.qml") >= 0)
                compare(mpvController.loads, 1)
                mpvController.playbackEnded(0, 0, "failed")
                verify(router.children[0].item.waiting)
                expected = "Player.qml"
            } else if (data.view === "set") {
                plexBackend.cardQueueReady([{ ratingKey: "1", type: "movie" }])
                verify(shown().indexOf("QueuePlay.qml") >= 0)
                compare(plexBackend.queueAsks, 1)
                expected = "QueuePlay.qml"
            }
            plexBackend[data.signal]()
            wait(0)
            verify(shown().indexOf(expected) >= 0, shown())
            var view = router.children[0].item
            if (data.view === "player") {
                var notice = noticeOf(view)
                verify(notice.visible)
                compare(notice.detail, "SIGNED OUT OF PLEX: OPEN THE PLEX MODULE TO SIGN IN")
                verify(!view.waiting)
            } else {
                compare(view.errorMessage, "SIGNED OUT OF PLEX\n\nOPEN THE PLEX MODULE TO SIGN IN")
                verify(!view.launching)
            }
            view.forceActiveFocus()
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // A card's playback writes no track to Plex as an item's own: not for
        // its first item (CardPlay), and not for the ones autoplay goes on
        // to, whose tracks are only matched to the first's by language. In
        // the module, the episode autoplay goes on to has them written, as
        // PLAY on its detail screen would.
        function test_plexCardWritesNoTracks_data() {
            return [{ tag: "card", card: true }, { tag: "module", card: false }]
        }
        function test_plexCardWritesNoTracks(data) {
            appCore.settings = { autoplay_next_episode: true }
            var first = { ratingKey: "10", partKey: "/library/parts/10", partId: "p10", title: "Episode 1",
                          audioStreams: [{ id: "a1", language: "eng" }],
                          subtitleStreams: [{ id: "0", language: "" }, { id: "s1", language: "eng" }],
                          selectedAudioId: "a1", selectedSubtitleId: "s1" }
            if (data.card) {
                var router = open("plex", "Root.qml", { cardRef: "plex://show/abc" })
                plexBackend.cardItemReady(first)
                verify(String(router.children[0].source).indexOf("Player.qml") >= 0)
            } else {
                open("plex", "Player.qml", Object.assign({ streamUrl: "http://plex/10", plexToken: "token" }, first))
            }
            compare(mpvController.loads, 1)
            compare(plexBackend.trackWrites, [])
            mpvController.playbackEnded(60000, 60000, "eof")
            compare(plexBackend.nextAsks, 1)
            plexBackend.nextEpisodeReady({ ratingKey: "11", partKey: "/library/parts/11", partId: "p11", title: "Episode 2",
                                           audioStreams: [{ id: "a2", language: "eng" }],
                                           subtitleStreams: [{ id: "0", language: "" }, { id: "s2", language: "eng" }] })
            compare(mpvController.loads, 2)
            compare(mpvController.urls[1], "http://plex/11")
            compare(plexBackend.trackWrites, data.card ? [] : [["audio", "a2", "p11"], ["subtitle", "s2", "p11"]])
        }

        // Jellyfin's and Emby's home screen (one shared view, each with its
        // module's backend): the server's libraries asked for and shown, and,
        // with none, where to choose them, by the module's name.
        function test_serverLibrariesByModule_data() {
            return [{ tag: "jellyfin", module: "jellyfin", name: "Jellyfin" },
                    { tag: "emby", module: "emby", name: "Emby" }]
        }
        function test_serverLibrariesByModule(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var other = data.module === "emby" ? jellyfinBackend : embyBackend
            moduleRoot.moduleName = data.name
            var page = open(data.module, "Libraries.qml", {})
            var said = function() {
                return shownTexts(page).map(function(t) { return t.text }).join("|")
            }
            verify(said().indexOf("LOADING...") >= 0, said())
            other.librariesLoaded([{ itemId: "l1", title: "Not This One", collectionType: "movies" }])
            verify(said().indexOf("Not This One") < 0, said())
            backend.librariesLoaded([])
            verify(said().indexOf("NO LIBRARIES\nSettings → " + data.name + " → Libraries chooses which are shown") >= 0,
                   said())
            backend.librariesLoaded([{ itemId: "l1", title: "Films", collectionType: "movies" }])
            tryVerify(function() { return said().indexOf("Films") >= 0 }, 1000, said())
        }

        // Jellyfin's and Emby's item page: ▲ ▼ step through the rows it
        // shows, round the ends: PLAY, Audio with audio streams, Subtitles
        // with subtitle streams. A video with subtitles and no audio stream
        // listed has no Audio row, and the cursor never stops on it.
        function test_serverItemStepsThroughTheRowsShown_data() {
            var audio = [{ id: "1", language: "eng", displayTitle: "English" }]
            var subs = [{ id: "2", language: "eng", displayTitle: "English" }]
            return [{ tag: "jellyfin, both", module: "jellyfin", audio: audio, subs: subs, down: [1, 2, 0], up: [2, 1, 0] },
                    { tag: "jellyfin, no audio stream", module: "jellyfin", audio: [], subs: subs, down: [2, 0], up: [2, 0] },
                    { tag: "emby, no audio stream", module: "emby", audio: [], subs: subs, down: [2, 0], up: [2, 0] },
                    { tag: "jellyfin, no subtitles", module: "jellyfin", audio: audio, subs: [], down: [1, 0], up: [1, 0] },
                    { tag: "jellyfin, neither", module: "jellyfin", audio: [], subs: [], down: [0], up: [0] }]
        }
        function test_serverItemStepsThroughTheRowsShown(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var page = open(data.module, "Item.qml", { item: { itemId: "e1", title: "Episode 1" } })
            backend.itemLoaded({ itemId: "e1", title: "Episode 1", overview: "", audioStreams: data.audio,
                                 subtitleStreams: data.subs })
            compare(page.focusRow, 0)
            var rows = []
            for (var i = 0; i < data.down.length; i++) {
                keyClick(Qt.Key_Down)
                rows.push(page.focusRow)
            }
            compare(rows, data.down)
            rows = []
            for (i = 0; i < data.up.length; i++) {
                keyClick(Qt.Key_Up)
                rows.push(page.focusRow)
            }
            compare(rows, data.up)
        }

        // Continue Watching and Next Up, back from an item opened on the
        // fourth row: the cursor on that item, wherever the list has put it
        // since (one played moves to the top), else on the fourth row, within
        // a list grown shorter (Jellyfin, Emby).
        function test_serverResumeListKeepsItsCursor_data() {
            return [{ tag: "jellyfin, continue watching", module: "jellyfin", mode: "resume" },
                    { tag: "jellyfin, next up", module: "jellyfin", mode: "up_next" },
                    { tag: "emby, continue watching", module: "emby", mode: "resume" },
                    { tag: "emby, next up", module: "emby", mode: "up_next" }]
        }
        function test_serverResumeListKeepsItsCursor(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var rows = function(ids) {
                return ids.map(function(id) { return { itemId: id, title: id, type: "movie" } })
            }
            var opened = function(navListState, ids) {
                var list = open(data.module, "Items.qml", { mode: data.mode, libraryName: "Films",
                                                            navListState: navListState })
                if (data.mode === "resume")
                    backend.continueWatchingLoaded(rowLists.of(rows(ids)))
                else
                    backend.upNextLoaded(rows(ids))
                return list
            }
            var list = opened(undefined, ["a", "b", "c", "d", "e"])
            compare(list.items.length, 5)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].params.item.itemId, "d")
            var left = root.navigations[0].listState
            loader.source = ""

            list = opened(left, ["d", "a", "b", "c", "e"])
            compare(currentItemId(list), "d")
            loader.source = ""
            list = opened(left, ["a", "b", "c", "e", "f"])
            compare(currentItemId(list), "e")
            loader.source = ""
            list = opened(left, ["a", "b"])
            compare(currentItemId(list), "b")
        }
        // A list takes a backend's error for its own only while it waits for
        // its rows: said then, and gone as the rows come after all (the
        // error was another request's). One that comes once the rows are
        // there (a request of a page left, failing late) is not this
        // list's, and isn't drawn over its rows. Plex's list and its
        // libraries, Jellyfin's and Emby's list and box set.
        function test_listErrorOnlyWhileWaiting_data() {
            var film = { ratingKey: "r1", itemId: "i1", title: "ALIEN", type: "movie" }
            var show = { ratingKey: "r2", itemId: "i2", title: "ALIEN NATION", type: "series" }
            var boxSet = { item: { itemId: "b1", title: "Alien" } }
            return [
                { tag: "plex list", module: "plex", view: "Items.qml", params: { listType: "library_all", sectionId: "7" },
                  answer: "itemsLoaded", rows: [film], error: "errorMessage" },
                { tag: "plex libraries", module: "plex", view: "Libraries.qml", params: {}, answer: "librariesLoaded",
                  rows: [{ key: "1", title: "FILMS", sectionId: "1", sectionType: "movie" }], error: "errorMsg" },
                { tag: "jellyfin list", module: "jellyfin", view: "Items.qml", params: { parentId: "l1" },
                  answer: "itemsLoaded", rows: [film], error: "errorMessage" },
                { tag: "emby list", module: "emby", view: "Items.qml", params: { parentId: "l1" },
                  answer: "itemsLoaded", rows: [film], error: "errorMessage" },
                { tag: "jellyfin box set", module: "jellyfin", view: "Boxset.qml", params: boxSet,
                  answer: "boxsetChildrenLoaded", rows: [film, show], error: "errorMessage" },
                { tag: "emby box set", module: "emby", view: "Boxset.qml", params: boxSet,
                  answer: "boxsetChildrenLoaded", rows: [film, show], error: "errorMessage" }
            ]
        }
        function test_listErrorOnlyWhileWaiting(data) {
            var backend = data.module === "plex" ? plexBackend : data.module === "emby" ? embyBackend : jellyfinBackend
            var page = open(data.module, data.view, data.params)
            backend[data.answer](rowLists.of(data.rows))
            backend.errorOccurred("LOAD DETAIL FAILED: HTTP 404")
            compare(page[data.error], "")
            loader.source = ""
            page = open(data.module, data.view, data.params)
            backend.errorOccurred("LOAD LIBRARY FAILED: HTTP 500")
            compare(page[data.error], "LOAD LIBRARY FAILED: HTTP 500")
            backend[data.answer](rowLists.of(data.rows))
            compare(page[data.error], "")
        }

        // The item a list view's cursor is on (its list of items, not of
        // letters).
        function currentItemId(list) {
            for (var i = 0; i < list.children.length; i++) {
                var child = list.children[i]
                if (child.currentIndex !== undefined && child.count > 0 && child.count === list.items.length)
                    return Rows.at(list.items, child.currentIndex).itemId
            }
            return ""
        }

        // The A–Z list (views/Components/LetterList.qml) on its own, as
        // Plex's, Jellyfin's and Emby's lists have it: its rows given, what
        // select chose, and back as the page's keys see it.
        Component {
            id: letterPage
            FocusScope {
                property alias list: list
                property var rows: []
                property var chosen: []
                property int backs: 0
                Keys.onPressed: function(event) { if (event.key === Qt.Key_Escape) backs++ }
                LetterList {
                    id: list
                    rows: parent.rows
                    letters: true
                    focus: true
                    onChosen: function(index) { parent.chosen = parent.chosen.concat([index]) }
                }
            }
        }
        function openLetters(rows) {
            loader.sourceComponent = undefined
            loader.sourceComponent = letterPage
            loader.item.rows = rows
            loader.item.forceActiveFocus()
            return loader.item
        }
        // The rows under the letters, a MenuList, and the letters' column.
        function rowsOf(list) {
            for (var i = 0; i < list.children.length; i++) {
                if (list.children[i].stopsAt !== undefined)
                    return list.children[i]
            }
            return null
        }
        function lettersOf(list) {
            for (var i = 0; i < list.children.length; i++) {
                if (list.children[i].highlightFollowsCurrentItem !== undefined)
                    return list.children[i]
            }
            return null
        }
        // A library in the order of its sort titles: "#" for a number, a
        // title's article left off where the server gave no sort title.
        function films() {
            return ["1917", "The Abyss", "Alien", "Big", "Brazil", "Clue", "Dune", "Elf", "Fargo", "The Goonies",
                    "Heat", "Jaws", "Krull", "Legend", "Moon", "Nope", "Old", "Psycho", "Rocky", "Tron", "Up",
                    "Willow", "Zoom"].map(function(title, i) {
                return { itemId: "f" + i, title: title, titleSort: title === "Alien" ? "alien" : "" }
            })
        }

        // The letters come from the rows (sortKey): "#" first, each with its
        // first row; a host's own key (Plex's folders, a name's literal first
        // letter) buckets them its way; with letters off there are none,
        // and ► stays in the rows.
        function test_letterListLettersFromSortKey() {
            var page = openLetters(films())
            var list = page.list
            var letters = function() { return list.letterIndex.map(function(l) { return l.letter }).join("") }
            compare(letters(), "#ABCDEFGHJKLMNOPRTUWZ")
            compare(list.letterIndex[1].firstIndex, 1)
            compare(list.letterIndex[2].firstIndex, 3)
            compare(list.letterIndex[7].letter + list.letterIndex[7].firstIndex, "G9")
            verify(lettersOf(list).visible)
            list.sortKey = function(row) { return list.bucket(row.title) }
            compare(letters(), "#ABCDEFHJKLMNOPRTUWZ")
            compare(list.letterIndex[1].firstIndex, 2)
            list.letters = false
            compare(list.letterIndex.length, 0)
            verify(!lettersOf(list).visible)
            keyClick(Qt.Key_Right)
            verify(!list.letterNavActive)
        }

        // ► takes the keys to the letter of the row the cursor is on; ▲ ▼
        // there jump the rows to the first under each letter, at the top of
        // the list, round the ends; select, ◄ and back return to the rows,
        // back no further, and select there is the host's.
        function test_letterListJumps() {
            var page = openLetters(films())
            var list = page.list
            var rows = rowsOf(list)
            var letters = lettersOf(list)
            var rowHeight = root.menuRowHeight
            for (var i = 0; i < 4; i++)
                keyClick(Qt.Key_Down)
            compare(list.currentIndex, 4)
            keyClick(Qt.Key_Right)
            verify(list.letterNavActive)
            compare(list.letterIndex[letters.currentIndex].letter, "B")
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, 5)
            fuzzyCompare(rows.contentY, rows.originY + 5 * rowHeight, 0.5)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            compare(list.currentIndex, 0)
            fuzzyCompare(rows.contentY, rows.originY, 0.5)
            keyClick(Qt.Key_Up)
            compare(list.letterIndex[letters.currentIndex].letter, "Z")
            compare(list.currentIndex, 22)
            fuzzyCompare(rows.contentY, rows.originY + rows.contentHeight - rows.height, 0.5)
            keyClick(Qt.Key_Return)
            verify(!list.letterNavActive)
            compare(page.chosen, [])
            keyClick(Qt.Key_Return)
            compare(page.chosen, [22])
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Left)
            verify(!list.letterNavActive)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Escape)
            verify(!list.letterNavActive)
            compare(page.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(page.backs, 1)
            loader.sourceComponent = undefined
        }

        // The rows dimmed while the letters have the keys (Dither): its
        // checkerboard painted as they first take them and kept from then
        // on, shown again at every turn to the letters without being
        // painted again; changed meanwhile (its colour), painted again as it
        // shows.
        function test_letterListDimsWithoutPaintingAgain() {
            var page = openLetters(films())
            var list = page.list
            // The rows' (the letters' own is the other way round).
            var dither = null
            for (var i = 0; i < list.children.length && !dither; i++) {
                if (list.children[i].phase !== undefined && list.children[i].stale !== undefined)
                    dither = list.children[i]
            }
            verify(!dither.visible)
            dither.color = "#ff0000"
            var paints = 0
            var counted = function() { paints++ }
            dither.paint.connect(counted)
            // Its art pixels: the first and the one diagonally on in the
            // colour, those beside them not.
            var checkered = function(colour) {
                var image = grabImage(dither)
                var px = dither.pixel
                var is = function(x, y) { return Qt.colorEqual(image.pixel(x, y), colour) }
                return is(0, 0) && is(px, px) && !is(px, 0) && !is(0, px)
            }
            keyClick(Qt.Key_Right)
            verify(dither.visible)
            tryVerify(function() { return !dither.stale })
            compare(paints, 1)
            verify(checkered("#ff0000"))
            for (i = 0; i < 3; i++) {
                keyClick(Qt.Key_Left)
                verify(!dither.visible)
                keyClick(Qt.Key_Right)
                verify(dither.visible)
                waitForRendering(dither)
            }
            wait(50)
            compare(paints, 1)
            verify(checkered("#ff0000"))
            keyClick(Qt.Key_Left)
            dither.color = "#00ff00"
            keyClick(Qt.Key_Right)
            tryVerify(function() { return paints === 2 && !dither.stale })
            verify(checkered("#00ff00"))
            dither.paint.disconnect(counted)
            loader.sourceComponent = undefined
        }

        // In Flat Panel's frame, where the rows come a page at a time, a
        // letter turns to the page its first row is on: the page's rows from
        // its top, as the frame says, not that row at the top.
        function test_letterListJumpsToAPage() {
            root.menuLayout = "Flat Panel"
            var page = openLetters(films())
            var list = page.list
            var rows = rowsOf(list)
            var per = Math.floor(rows.height / root.chrome.rowHeight + 0.001)
            tryCompare(root.chrome, "pages", Math.ceil(23 / per))
            keyClick(Qt.Key_Right)
            // To N, the 15th row's letter: on the second page, not at its top.
            while (list.letterIndex[lettersOf(list).currentIndex].letter !== "N")
                keyClick(Qt.Key_Down)
            compare(list.currentIndex, 15)
            verify(15 % per !== 0)
            compare(root.chrome.page, Math.floor(15 / per))
            fuzzyCompare(rows.contentY, rows.originY + root.chrome.page * per * root.chrome.rowHeight, 0.5)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, 16)
            fuzzyCompare(rows.contentY, rows.originY + root.chrome.page * per * root.chrome.rowHeight, 0.5)
            loader.sourceComponent = undefined
        }

        // ▲ ▼ past an edge glide the rows after the cursor, as Plex's list
        // moved before it was a LetterList: the ListView following its
        // current row at its own pace (highlightMoveVelocity, 400 pixels a
        // second), in every layout that scrolls its rows (Standard,
        // Camcorder's pane, Studio Monitor's and Broadcast's frames, rows
        // drawn as MonitorRows there). Keys held step as fast as they come;
        // round the ends and to a letter the rows land at once. Flat Panel
        // turns its pages at once.
        function test_letterListGlides_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true },
                    { tag: "Studio Monitor", layout: "Studio Monitor", framed: false },
                    { tag: "Broadcast", layout: "Broadcast", framed: false },
                    { tag: "Flat Panel", layout: "Flat Panel", framed: false }]
        }
        function test_letterListGlides(data) {
            root.menuLayout = data.layout
            root.framed = data.framed
            var page = openLetters(films())
            var list = page.list
            var rows = rowsOf(list)
            var view = null
            var find = function(item) {
                for (var i = 0; i < item.children.length && !view; i++) {
                    if (item.children[i].highlightMoveVelocity !== undefined)
                        view = item.children[i]
                    else
                        find(item.children[i])
                }
            }
            find(rows)
            verify(view !== null)
            var rowHeight = view.itemAtIndex(0).height
            var shown = Math.floor(rows.height / rowHeight + 0.001)
            verify(shown < 20, "more rows than show: " + shown)
            var settled = function(y) { return Math.abs(rows.contentY - y) < 0.5 }
            // A glide is over once the ListView's highlight, which the rows
            // follow, has reached the cursor's row: within half a pixel of
            // the end it can still be on its way, by a frame or more on a
            // slow machine, and a key pressed then races it.
            var glided = function(y) {
                return settled(y) && Math.abs(view.highlightItem.y - view.currentItem.y) < 0.01
            }
            // Within the rows shown nothing moves but the cursor.
            for (var i = 0; i < shown - 1; i++)
                keyClick(Qt.Key_Down)
            wait(50)
            verify(settled(rows.originY))

            if (data.layout === "Flat Panel") {
                // The next page, at once.
                keyClick(Qt.Key_Down)
                compare(list.currentIndex, shown)
                verify(settled(rows.originY + shown * root.chrome.rowHeight))
                loader.sourceComponent = undefined
                return
            }

            // Past the foot: the rows glide there, at the ListView's pace
            // (400 pixels a second at 480 lines, as many rows at any other).
            compare(view.highlightMoveVelocity, 400 * root.sh / 480)
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, shown)
            var below = rows.originY + (shown + 1) * rowHeight - rows.height
            verify(rows.contentY < below - 0.5, "gliding, not there at once: " + rows.contentY)
            tryVerify(function() { return glided(below) }, 2000)

            // Held: each press a row on at once, the rows following.
            for (i = 0; i < 5; i++)
                keyPress(Qt.Key_Down, Qt.NoModifier, -1)
            keyRelease(Qt.Key_Down)
            compare(list.currentIndex, shown + 5)
            below += 5 * rowHeight
            verify(rows.contentY < below - 0.5)
            tryVerify(function() { return glided(below) }, 3000)
            // And back up past the top of what shows: gliding too. The top
            // is the first row shown whole: where the rows' height is no
            // whole number of rows (a layout's frame under another font),
            // the row above it shows in part, and the cursor on that one
            // would move the rows already.
            var top = Math.ceil((rows.contentY - rows.originY) / rowHeight - 0.001)
            var at = rows.contentY
            while (list.currentIndex > top)
                keyClick(Qt.Key_Up)
            tryVerify(function() { return glided(at) }, 3000)
            keyClick(Qt.Key_Up)
            verify(rows.contentY > rows.originY + (top - 1) * rowHeight + 0.5)
            tryVerify(function() { return glided(rows.originY + (top - 1) * rowHeight) }, 2000)

            // Round the top to the last row: at once.
            list.currentIndex = 0
            rows.positionViewAtIndex(0, ListView.Beginning)
            keyClick(Qt.Key_Up)
            compare(list.currentIndex, 22)
            verify(settled(rows.originY + rows.contentHeight - rows.height))
            // To a letter: at once, its first row at the top.
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Down)
            compare(list.letterIndex[lettersOf(list).currentIndex].letter, "#")
            compare(list.currentIndex, 0)
            verify(settled(rows.originY))
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, 3)
            verify(settled(Math.min(rows.originY + 3 * rowHeight, rows.originY + rows.contentHeight - rows.height)))
            loader.sourceComponent = undefined
        }

        // The letters follow the cursor's row as ▲ ▼ move it, and round an
        // end of the list go round theirs: to the last letter from the first
        // row up, even where the last row is under "#".
        function test_letterListFollowsTheCursor() {
            var page = openLetters(films().concat([{ itemId: "x", title: "Ölmez", titleSort: "ölmez" }]))
            var list = page.list
            var letters = lettersOf(list)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(list.letterIndex[letters.currentIndex].letter, "A")
            keyClick(Qt.Key_Down)
            compare(list.letterIndex[letters.currentIndex].letter, "B")
            for (var i = 0; i < 4; i++)
                keyClick(Qt.Key_Up)
            compare(list.currentIndex, 23)
            compare(letters.currentIndex, list.letterIndex.length - 1)
            keyClick(Qt.Key_Right)
            compare(list.letterIndex[letters.currentIndex].letter, "#")
            loader.sourceComponent = undefined
        }

        // The mouse over a letter (Hover.js), with the keys in the letters,
        // is ▲ ▼ to it: the cursor on the letter and the rows jumped to the
        // first under it, at the top of the list. With the keys in the rows
        // the letters are not the mouse's. In Standard, and in Camcorder's
        // pane.
        function test_letterListMouseOnALetter_data() {
            return [{ tag: "Standard", layout: "Standard", framed: false },
                    { tag: "Camcorder", layout: "Camcorder", framed: true }]
        }
        function test_letterListMouseOnALetter(data) {
            root.menuLayout = data.layout
            root.framed = data.framed
            var page = openLetters(films())
            var list = page.list
            var rows = rowsOf(list)
            var letters = lettersOf(list)
            var hover = function(index) {
                var cell = letters.itemAtIndex(index)
                verify(cell !== null, "letter " + index + " drawn")
                var p = cell.mapToItem(root, cell.width / 2, cell.height / 2)
                Hover.follow(root, root.Window.activeFocusItem, p.x, p.y)
            }
            hover(3)
            compare(letters.currentIndex, 0)
            compare(list.currentIndex, 0)
            keyClick(Qt.Key_Right)
            verify(list.letterNavActive)
            // C: Clue, the sixth row.
            hover(3)
            compare(list.letterIndex[letters.currentIndex].letter, "C")
            compare(list.currentIndex, 5)
            fuzzyCompare(rows.contentY, rows.originY + 5 * root.menuRowHeight, 0.5)
            // And back up to #, as ▲ would go.
            hover(0)
            compare(list.currentIndex, 0)
            fuzzyCompare(rows.contentY, rows.originY, 0.5)
            hover(2)
            keyClick(Qt.Key_Return)
            verify(!list.letterNavActive)
            compare(list.currentIndex, 3)
            root.framed = false
            loader.sourceComponent = undefined
        }

        // Back in a list, the cursor where it was as the list was left: on
        // the item it was on (its itemId) wherever it is now, else on the
        // same row, the last of a list grown shorter, and into view.
        function test_letterListRestore() {
            var page = openLetters(films())
            var list = page.list
            var rows = rowsOf(list)
            list.restore({ currentIndex: 3, itemId: "f9" })
            compare(list.currentIndex, 9)
            list.restore({ currentIndex: 3, itemId: "gone" })
            compare(list.currentIndex, 3)
            list.restore({ currentIndex: 40 })
            compare(list.currentIndex, 22)
            fuzzyCompare(rows.contentY, rows.originY + rows.contentHeight - rows.height, 0.5)
            list.restore({})
            compare(list.currentIndex, 0)
            fuzzyCompare(rows.contentY, rows.originY, 0.5)
            page.rows = []
            list.restore({ currentIndex: 2 })
            compare(list.count, 0)
            loader.sourceComponent = undefined
        }

        // Plex's list (modules/plex/views/Items.qml), each kind of it: what
        // it asks the backend for, the one answer that fills it (any other
        // leaves it waiting), and what select on its first row opens, with
        // the cursor's row to come back to.
        function test_plexListKinds_data() {
            var film = { ratingKey: "r1", title: "ALIEN", type: "movie" }
            return [
                { tag: "library_all", asks: "library_all 7", answer: "itemsLoaded", rows: [film], opens: "Item.qml" },
                { tag: "hub_items", asks: "hub /hub/9", answer: "itemsLoaded", rows: [film], opens: "Item.qml" },
                { tag: "collection_items", asks: "collection rk", answer: "itemsLoaded", rows: [film],
                  opens: "Item.qml" },
                { tag: "playlist_items", asks: "playlist rk", answer: "itemsLoaded",
                  rows: [{ ratingKey: "s1", title: "KNIGHT RIDER", type: "show" }], opens: "QueuePlay.qml",
                  params: { shuffle: false, title: "Night" } },
                { tag: "category_items", asks: "category 7 genre", answer: "itemsLoaded",
                  rows: [{ ratingKey: "a b", title: "SCI FI", type: "genre_item", _filterKey: "genre" }],
                  opens: "Items.qml", params: { listType: "category_items", sectionId: "7", categoryKey: "genre=a%20b" } },
                { tag: "continue_watching", asks: "continue watching", answer: "continueWatchingLoaded", rows: [film],
                  opens: "Item.qml" },
                { tag: "hubs", asks: "hubs 7", answer: "hubsLoaded", rows: [{ title: "RECENT", key: "/hub/1" }],
                  opens: "Items.qml", params: { listType: "hub_items", title: "RECENT", hubKey: "/hub/1" } },
                { tag: "collections", asks: "collections 7", answer: "collectionsLoaded",
                  rows: [{ ratingKey: "c1", title: "80S", type: "collection" }],
                  opens: "Items.qml", params: { listType: "collection_items", ratingKey: "c1" } },
                { tag: "playlists", asks: "playlists 7", answer: "playlistsLoaded",
                  rows: [{ ratingKey: "p1", title: "NIGHT", type: "playlist" }],
                  opens: "Items.qml", params: { listType: "playlist_items", ratingKey: "p1" } },
                { tag: "categories", asks: "categories 7", answer: "categoriesLoaded",
                  rows: [{ key: "hdr", title: "HDR", filterType: "boolean" }],
                  opens: "Items.qml", params: { listType: "category_items", sectionId: "7", categoryKey: "hdr=1" } },
                { tag: "folders", asks: "folder 7 /top", answer: "folderLoaded",
                  rows: [{ title: "ACTION", type: "folder", folderKey: "/k1" }],
                  opens: "Items.qml", params: { listType: "folders", folderKey: "/k1", folderTrail: "A / ACTION" } }
            ]
        }
        function test_plexListKinds(data) {
            plexBackend.listAsks = []
            var list = open("plex", "Items.qml", { listType: data.tag, sectionId: "7", hubKey: "/hub/9", ratingKey: "rk",
                                                   categoryKey: "genre", folderKey: "/top", folderTrail: "A",
                                                   title: "Night", libraryName: "Films" })
            compare(plexBackend.listAsks, [data.asks])
            var answers = ["itemsLoaded", "continueWatchingLoaded", "hubsLoaded", "collectionsLoaded",
                           "playlistsLoaded", "categoriesLoaded", "folderLoaded"]
            for (var i = 0; i < answers.length; i++) {
                if (answers[i] !== data.answer)
                    plexBackend[answers[i]](rowLists.of([{ ratingKey: "w", title: "NOT THIS ONE", type: "movie" }]))
            }
            verify(list.isLoading)
            compare(list.items.length, 0)
            plexBackend[data.answer](rowLists.of(data.rows))
            verify(!list.isLoading)
            compare(list.items.length, data.rows.length)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, data.opens)
            compare(root.navigations[0].listState.currentIndex, 0)
            for (var key in data.params || {})
                compare(root.navigations[0].params[key], data.params[key], key)
        }

        // Plex's A–Z panel: a library's always, a folder's only where its
        // rows are in the order of their letters, a name's own first letter
        // ("THE ABYSS" under T); and back on the row left, PLAY ALL and
        // SHUFFLE counted among a playlist's rows.
        function test_plexListLetters() {
            var films = [{ ratingKey: "a", title: "1917" }, { ratingKey: "b", title: "THE ABYSS" },
                         { ratingKey: "c", title: "ALIEN", titleSort: "alien" }, { ratingKey: "d", title: "BIG" }]
            var lettersOf = function(view) {
                for (var i = 0; i < view.children.length; i++) {
                    if (view.children[i].letterIndex !== undefined)
                        return view.children[i].letterIndex.map(function(l) { return l.letter }).join("")
                }
                return null
            }
            var view = open("plex", "Items.qml", { listType: "library_all", sectionId: "7", libraryName: "Films" })
            plexBackend.itemsLoaded(rowLists.of(films))
            compare(lettersOf(view), "#AB")
            loader.source = ""
            view = open("plex", "Items.qml", { listType: "folders", sectionId: "7", libraryName: "Films" })
            plexBackend.folderLoaded(rowLists.of(films))
            compare(lettersOf(view), "")
            loader.source = ""
            view = open("plex", "Items.qml", { listType: "folders", sectionId: "7", libraryName: "Films" })
            plexBackend.folderLoaded(rowLists.of([films[0], films[2], films[3], films[1]]))
            compare(lettersOf(view), "#ABT")
            loader.source = ""
            view = open("plex", "Items.qml", { listType: "playlist_items", ratingKey: "p1", libraryName: "Films",
                                               navListState: { currentIndex: 5 } })
            plexBackend.itemsLoaded(rowLists.of(films))
            compare(view.rows.length, 6)
            compare(Rows.at(view.rows, 0).__action, "play_all")
            keyClick(Qt.Key_Return)
            compare(root.navigations[0].params.item.ratingKey, "d")
            compare(root.navigations[0].listState.currentIndex, 5)
        }

        function openJellyfinPlayer(module) {
            return open(module, "Player.qml", { streamUrl: "http://server/stream", itemId: "e1",
                                                mediaSourceId: "e1", title: "Episode 1" })
        }

        // Autoplay's next episode: its PlaybackInfo fails, or back while it
        // is on its way. Back to the detail screen, its stream dropped, and
        // nothing reported of an episode that never started, not even as the
        // view goes: a stop at 0 would wipe its resume point (Jellyfin, then
        // Emby).
        function test_serverNextEpisodeFailureGoesBack_data() {
            return [{ tag: "jellyfin", module: "jellyfin", back: false },
                    { tag: "emby", module: "emby", back: false },
                    { tag: "jellyfin, back", module: "jellyfin", back: true },
                    { tag: "emby, back", module: "emby", back: true }]
        }
        function test_serverNextEpisodeFailureGoesBack(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            appCore.settings = { autoplay_next_episode: true }
            var player = openJellyfinPlayer(data.module)
            compare(mpvController.loads, 1)
            player.playbackStarted = true
            verify(!tapeOf(player).visible)
            mpvController.playbackEnded(60000, 60000, "eof")
            compare(backend.nextAsks, 1)
            verify(tapeOf(player).visible)
            var stops = backend.stops
            backend.nextEpisodeReady({ itemId: "e2", mediaSourceId: "e2", title: "Episode 2",
                                       audioStreams: [], subtitleStreams: [] })
            compare(backend.asks, 1)
            if (data.back) {
                keyClick(Qt.Key_Escape)
            } else {
                backend.errorOccurred("PLAYBACK INFO FAILED: Host unreachable")
                compare(root.backs, 0)
                keyClick(Qt.Key_Escape)
            }
            compare(root.backs, 1)
            compare(backend.cancels, 1)
            compare(mpvController.loads, 1)
            loader.source = ""
            compare(backend.stops, stops)
        }

        // Back while a direct play's fallback transcode is on its way: the
        // player leaves, reporting the playback stopped as a failed one.
        function test_serverBackWhileWaiting_data() {
            return [{ tag: "jellyfin", module: "jellyfin" }, { tag: "emby", module: "emby" }]
        }
        function test_serverBackWhileWaiting(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            openJellyfinPlayer(data.module)
            mpvController.playbackEnded(0, 0, "failed")
            compare(backend.asks, 1)
            var stops = backend.stops
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.keys.length, 0)
            compare(backend.cancels, 1)
            compare(backend.stops, stops + 1)
        }

        // A transcode's AUDIO and SUBTITLE buttons in mpv's OSC, the stream
        // carrying no other track to cycle to: the next track asked for as a
        // new transcode, where the video had got to, the old one reported
        // stopped, and the player stays. Audio goes round its tracks, the
        // subtitles round theirs and off. Jellyfin's subtitle is burnt into
        // the picture; Emby's text one is handed to mpv beside the stream,
        // its image one burnt in.
        function test_serverTrackSwitchMidTranscode_data() {
            return [{ tag: "jellyfin", module: "jellyfin" }, { tag: "emby", module: "emby" }]
        }
        function test_serverTrackSwitchMidTranscode(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var player = open(data.module, "Player.qml", {
                streamUrl: "http://server/videos/e1/master.m3u8", playMethod: "Transcode",
                subtitlesBeside: data.module === "emby", itemId: "e1", mediaSourceId: "e1",
                title: "Episode 1", selectedAudioId: "1", selectedSubtitleId: "",
                audioStreams: [{ id: 1, language: "eng", displayTitle: "English 5.1" },
                               { id: 2, language: "fra", displayTitle: "French" }],
                subtitleStreams: [{ id: 3, language: "eng", displayTitle: "English", subUrl: "http://server/e1/3.srt" },
                                  { id: 4, language: "fra", displayTitle: "French PGS" }] })
            compare(mpvController.loads, 1)
            compare(mpvController.extraArgs[0], ["--script-opts-append=transcode-sub=Off",
                                                 "--script-opts-append=sub-cycle=1",
                                                 "--script-opts-append=transcode-audio=English_5.1",
                                                 "--script-opts-append=audio-cycle=1"])
            var stops = backend.stops

            mpvController.position = 30000
            mpvController.audioCycleRequested()
            mpvController.playbackEnded(30000, 60000, "stopped")
            compare(root.backs, 0)
            compare(backend.stops, stops + 1)
            compare(backend.asks, 1)
            compare(backend.lastAsk, ["e1", "e1", 2, -1, true])
            verify(player.waiting)
            backend.streamUrlReady("http://server/videos/e1/master.m3u8?audio=2", "Transcode", data.module === "emby")
            compare(mpvController.loads, 2)
            compare(mpvController.starts[1], 30)
            compare(mpvController.extraArgs[1][2], "--script-opts-append=transcode-audio=French")

            var emby = data.module === "emby"
            var steps = [{ sub: 3, name: "English", track: emby ? 0 : -2, files: emby ? ["http://server/e1/3.srt"] : [] },
                         { sub: 4, name: "French_PGS", track: -2, files: [] },
                         { sub: -1, name: "Off", track: -2, files: [] }]
            for (var i = 0; i < steps.length; i++) {
                mpvController.subtitleCycleRequested()
                mpvController.playbackEnded(30000, 60000, "stopped")
                compare(backend.lastAsk, ["e1", "e1", 2, steps[i].sub, true])
                backend.streamUrlReady("http://server/videos/e1/master.m3u8?subtitle=" + steps[i].sub, "Transcode",
                                       data.module === "emby")
                compare(mpvController.loads, 3 + i)
                compare(mpvController.starts[2 + i], 30)
                compare(mpvController.extraArgs[2 + i][0], "--script-opts-append=transcode-sub=" + steps[i].name)
                compare(mpvController.subTracks[2 + i], steps[i].track)
                compare(mpvController.subFiles[2 + i], steps[i].files)
            }
            compare(root.backs, 0)
            compare(backend.stops, stops + 4)
        }

        // The subtitle mpv is started on, direct-played: OFF is none at all
        // (-2), and one in the file itself is numbered as mpv numbers it, the
        // file's own first and sidecars after, whatever the server lists
        // before it. Plex loads
        // every sidecar, Jellyfin and Emby the one chosen only.
        function test_subtitleTrackAsMpvNumbersIt_data() {
            var plexSubs = [{ id: "0", displayTitle: "OFF" },
                            { id: "21", displayTitle: "ENGLISH (SRT EXTERNAL)", subUrl: "http://plex/s/21.srt" },
                            { id: "22", displayTitle: "ENGLISH PGS" },
                            { id: "23", displayTitle: "FRENCH (SRT EXTERNAL)", subUrl: "http://plex/s/23.srt" },
                            { id: "24", displayTitle: "FRENCH PGS" }]
            var serverSubs = [{ id: "5", displayTitle: "English (external)", external: true,
                                subUrl: "http://server/e1/5.srt" },
                              { id: "6", displayTitle: "German (external sup)", external: true },
                              { id: "3", displayTitle: "English PGS" },
                              { id: "4", displayTitle: "French PGS" }]
            var plexFiles = ["http://plex/s/21.srt", "http://plex/s/23.srt"]
            return [{ tag: "plex off", module: "plex", subs: plexSubs, sel: "0", track: -2, files: plexFiles },
                    { tag: "plex first in the file", module: "plex", subs: plexSubs, sel: "22", track: 1, files: plexFiles },
                    { tag: "plex second in the file", module: "plex", subs: plexSubs, sel: "24", track: 2, files: plexFiles },
                    { tag: "plex sidecar", module: "plex", subs: plexSubs, sel: "23", track: 0,
                      files: ["http://plex/s/23.srt", "http://plex/s/21.srt"] },
                    { tag: "jellyfin first in the file", module: "jellyfin", subs: serverSubs, sel: "3", track: 1, files: [] },
                    { tag: "jellyfin second in the file", module: "jellyfin", subs: serverSubs, sel: "4", track: 2, files: [] },
                    { tag: "jellyfin beside the file", module: "jellyfin", subs: serverSubs, sel: "6", track: -2, files: [] },
                    { tag: "emby second in the file", module: "emby", subs: serverSubs, sel: "4", track: 2, files: [] },
                    { tag: "emby sidecar", module: "emby", subs: serverSubs, sel: "5", track: 0,
                      files: ["http://server/e1/5.srt"] }]
        }
        function test_subtitleTrackAsMpvNumbersIt(data) {
            if (data.module === "plex")
                open("plex", "Player.qml", { streamUrl: "http://plex/10", plexToken: "token",
                                             ratingKey: "10", partKey: "/library/parts/10", title: "Episode 1",
                                             subtitleStreams: data.subs, selectedSubtitleId: data.sel })
            else
                open(data.module, "Player.qml", { streamUrl: "http://server/Videos/e1/stream?static=true",
                                                  itemId: "e1", mediaSourceId: "e1", title: "Episode 1",
                                                  subtitleStreams: data.subs, selectedSubtitleId: data.sel })
            compare(mpvController.loads, 1)
            compare(mpvController.subTracks[0], data.track)
            compare(mpvController.subFiles[0], data.files)
        }

        // A Plex transcode's subtitle is burnt into the picture: mpv shows
        // none of its own (-2).
        function test_plexTranscodeShowsNoSubtitleTrack() {
            open("plex", "Player.qml", { streamUrl: "http://plex/transcode/10.m3u8", plexToken: "token",
                                         ratingKey: "10", partKey: "/library/parts/10", title: "Episode 1",
                                         isTranscoding: true })
            compare(mpvController.loads, 1)
            compare(mpvController.subTracks[0], -2)
        }

        // The view's on-screen keyboard.
        function keyboardOf(item) {
            for (var i = 0; i < item.children.length; i++) {
                if (item.children[i].okCol !== undefined)
                    return item.children[i]
            }
            return null
        }
        // Types on it as a remote does: the box to each key, then select.
        function typeOn(keyboard, text) {
            for (var t = 0; t < text.length; t++) {
                var found = false
                // As it is, else with SHIFT.
                for (var tries = 0; tries < 2 && !found; tries++) {
                    for (var r = 0; r < keyboard.rows.length && !found; r++) {
                        var c = keyboard.rows[r].indexOf(text[t])
                        if (c >= 0) {
                            keyboard.moveTo(r, c)
                            keyClick(Qt.Key_Return)
                            found = true
                        }
                    }
                    if (!found) {
                        keyboard.moveTo(keyboard.rows.length - 1, 0)  // SHIFT
                        keyClick(Qt.Key_Return)
                    }
                }
                verify(found, "a key for " + text[t])
            }
        }
        function okOn(keyboard) {
            keyboard.moveTo(keyboard.rows.length - 1, keyboard.okCol)
            keyClick(Qt.Key_Return)
        }

        // Jellyfin: select on the address opens the keyboard on http://, its
        // signs type the rest, OK goes on to Quick Connect, which connects
        // with it. The field shows it as typed.
        function test_jellyfinSignInOnTheKeyboard() {
            moduleRoot.moduleId = "com.osdos.jellyfin"
            var auth = open("jellyfin", "Auth.qml", {})
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(auth)
            verify(keyboard.visible)
            compare(keyboard.text, "http://")
            // On text there, the box starts on OK.
            compare(keyboard.row, keyboard.rows.length - 1)
            compare(keyboard.col, keyboard.okCol)
            typeOn(keyboard, "nas.local:8096/jf")
            okOn(keyboard)
            verify(!keyboard.visible)
            compare(auth.serverUrl, "http://nas.local:8096/jf")
            compare(auth.focusIndex, 1)
            keyClick(Qt.Key_Return)
            compare(jellyfinBackend.signIns, [["quick", "http://nas.local:8096/jf"]])
        }

        // Back from a Quick Connect that failed: the address typed is still
        // there.
        function test_jellyfinKeepsTheAddressAfterQuickConnect() {
            var auth = open("jellyfin", "Auth.qml", { navListState: { serverUrl: "http://nas:8096" } })
            compare(auth.serverUrl, "http://nas:8096")
        }

        // The NFC screen with no reader: what to plug in; with a reader found
        // that the user has no permission on, that it can't be reached and the
        // backend's line naming the script that gives access, kept on the
        // screen; with the reader, its name.
        function test_nfcReaderProblem() {
            var items = open("nfc_reader", "Items.qml", {})
            var lines = function() {
                return shownTexts(items).map(function(text) { return text.text })
            }
            verify(lines().indexOf("Reader not connected") >= 0, lines().join(" | "))
            verify(lines().indexOf("Connect a PN532 USB reader") >= 0, lines().join(" | "))

            var problem = "No access to /dev/serial/by-id/usb-1a86_USB_Serial-if00-port0: run scripts/setup-nfc-reader.sh"
            nfcReaderBackend.readerProblem = problem
            verify(lines().indexOf("No access to the reader") >= 0, lines().join(" | "))
            verify(lines().indexOf("Connect a PN532 USB reader") < 0, lines().join(" | "))
            var shown = shownTexts(items).filter(function(text) { return text.text === problem })
            compare(shown.length, 1)
            var at = shown[0].mapToItem(root, 0, 0)
            verify(at.x >= 0 && at.x + shown[0].width <= root.sw, "the line is on the screen: " + at.x + " + " + shown[0].width)

            nfcReaderBackend.readerProblem = ""
            nfcReaderBackend.readerConnected = true
            nfcReaderBackend.readerName = "PN532 v1.6 (/dev/ttyUSB0)"
            verify(lines().indexOf("Tap a card to play") >= 0, lines().join(" | "))
            verify(lines().indexOf("PN532 v1.6 (/dev/ttyUSB0)") >= 0, lines().join(" | "))
        }

        // Every line of text an item shows, itself or below it, but what is
        // typed in a field (a TextInput, cut by its frame).
        function shownTexts(item, found) {
            found = found || []
            if (!item.visible)
                return found
            if (item.elide !== undefined && item.contentWidth !== undefined && item.text !== "")
                found.push(item)
            for (var i = 0; i < item.children.length; i++)
                shownTexts(item.children[i], found)
            return found
        }
        // A line between the title bar and the hint bar (whose own line
        // starts at 0.85 of the height).
        function inBody(text) {
            var top = text.mapToItem(root, 0, 0).y
            return top > root.sh * 0.2 && top < root.sh * 0.84
        }
        // Drawn whole inside the page: no wider than its own line, the line
        // within the content's width, and above the hint bar.
        function insidePage(text) {
            var at = text.mapToItem(root, 0, 0)
            var box = root.contentBox
            return text.contentWidth <= text.width + 1
                && at.x >= box.x - 1 && at.x + text.width <= box.x + box.width + 1
                && at.y + text.height <= root.sh * 0.85
        }

        // The sign-in pages (Jellyfin's two, Emby's, Plex's) with an error
        // as long as Qt's own for a request the server turned down, the
        // address in it: drawn whole inside the page, wrapped or cut, every
        // other line of the page inside it too (Quick Connect's own address
        // line with a long address), and what the page was waiting for no
        // longer said beside it. A server's own address can be one long
        // name of dots, with no place in it for a line to break (Jellyfin's
        // and Emby's); Plex's sign-in asks plex.tv alone.
        function test_signInErrorStaysInsideThePage_data() {
            return [{ tag: "jellyfin", module: "jellyfin", view: "Auth.qml" },
                    { tag: "jellyfin, quick connect", module: "jellyfin", view: "QuickConnect.qml", approved: false },
                    { tag: "jellyfin, after the approval", module: "jellyfin", view: "QuickConnect.qml", approved: true },
                    { tag: "emby", module: "emby", view: "Auth.qml" },
                    { tag: "plex", module: "plex", view: "PinAuth.qml" }]
        }
        function test_signInErrorStaysInsideThePage(data) {
            var address = "http://jellyfin.media.home.internal.mycompanydomain.example.com:8096"
            var error = data.module === "plex"
                ? "PIN REQUEST FAILED: Error transferring https://plex.tv/api/v2/pins?strong=true"
                  + " - server replied: Service Unavailable"
                : "CONNECTION FAILED: Error transferring " + address
                  + "/QuickConnect/Initiate - server replied: Service Unavailable"
            var waitingFor = ["CONNECTING...", "Connecting", "Waiting", "Approved", "Requesting Pin..."]
            function said(page, what) {
                return shownTexts(page).filter(function(text) { return what.indexOf(text.text) >= 0 }).length
            }
            var page
            if (data.view === "QuickConnect.qml") {
                page = open("jellyfin", data.view, { serverUrl: address, code: "123456", secret: "secret" })
                compare(said(page, ["Waiting"]), 1)
                for (var line of shownTexts(page).filter(inBody))
                    verify(insidePage(line), line.text)
                if (data.approved) {
                    jellyfinBackend.quickConnectApproved()
                    compare(said(page, ["Approved"]), 1)
                    jellyfinBackend.errorOccurred(error)
                } else {
                    jellyfinBackend.quickConnectFailed(error)
                }
            } else if (data.module === "jellyfin") {
                page = open("jellyfin", data.view, { navListState: { serverUrl: address } })
                page.focusIndex = 1
                keyClick(Qt.Key_Return)
                compare(said(page, ["CONNECTING..."]), 1)
                jellyfinBackend.quickConnectFailed(error)
            } else if (data.module === "emby") {
                page = open("emby", data.view, {})
                embyBackend.errorOccurred(error)
            } else {
                page = open("plex", data.view, {})
                plexBackend.pinReady("ABCD", "1")
                compare(said(page, ["Waiting"]), 1)
                plexBackend.errorOccurred(error)
            }
            compare(said(page, [error]), 1)
            compare(said(page, waitingFor), 0)
            var lines = shownTexts(page).filter(inBody)
            verify(lines.length > 0)
            for (var shown of lines)
                verify(insidePage(shown), shown.text)
        }

        // Playlists' first page: the playlists first, the cursor on the
        // first, then the NEW lines under a heading; with none, the NEW
        // lines alone. A playlist made there opens, and back from it lands
        // on it. A playlist's page opens on ADD VIDEOS while it is empty,
        // on PLAY once it has videos.
        function test_playlistsPage() {
            var linesOf = function(page) { return page.rows.map(function(r) { return r.label }) }
            var page = open("playlists", "Playlists.qml", {})
            compare(linesOf(page), ["New Online Playlist", "New Offline Playlist"])
            compare(page.rows[0].type, "new")
            loader.source = ""
            playlistsBackend.lists = [{ id: "p1", name: "Night", kind: "online", count: 2, ready: 0 },
                                      { id: "p2", name: "Trip", kind: "offline", count: 3, ready: 1 }]
            page = open("playlists", "Playlists.qml", {})
            compare(linesOf(page), ["Night", "Trip", "New", "New Online Playlist", "New Offline Playlist"])
            compare(page.rows[2].type, "section")
            var list = null
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].currentIndex !== undefined && typeof page.children[i].step === "function")
                    list = page.children[i]
            }
            compare(list.currentIndex, 0)
            // Down from Trip passes over the heading.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(page.rows[list.currentIndex].label, "New Online Playlist")
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(page)
            verify(keyboard.visible)
            typeOn(keyboard, "TV")
            okOn(keyboard)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Playlist.qml")
            compare(root.navigations[0].params.playlistId, "p3")
            compare(page.rows[list.currentIndex].id, "p3")
            compare(root.navigations[0].listState.currentIndex, list.currentIndex)

            // Its page, empty: on ADD VIDEOS.
            playlistsBackend.items = []
            var pageOf = open("playlists", "Playlist.qml", { playlistId: "p3" })
            compare(pageOf.currentRow.type, "add")
            playlistsBackend.items = [{ id: "v1", title: "A" }]
            pageOf = open("playlists", "Playlist.qml", { playlistId: "p1" })
            compare(pageOf.currentRow.type, "play")

            // Add to Playlist reads the same way: the playlists first, the
            // cursor on the first, a line, then the NEW ones.
            loader.source = ""
            loader.setSource(Qt.resolvedUrl("../../views/Components/PlaylistAdder.qml"))
            var adder = loader.item
            verify(adder !== null)
            adder.offer("com.osdos.local_files", { title: "A Film", path: "/films/A.mkv" })
            compare(adder.choices.map(function(c) { return c.divider ? "—" : c.label }),
                    ["Night", "Trip (Offline)", "TV", "—", "New Online Playlist", "New Offline Playlist"])
            compare(adder.choiceIndex, 0)
            keyClick(Qt.Key_Up)
            compare(adder.choiceIndex, 5)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            compare(adder.choiceIndex, 2)
        }

        // Back to the first page from the last playlist's, which was taken
        // off there: the cursor on the line now in its place that it stops
        // on, NEW ONLINE PLAYLIST, not on the heading, and select there
        // names a new one.
        function test_playlistsPageBackAfterTheLastTakenOff() {
            playlistsBackend.lists = [{ id: "p1", name: "Night", kind: "online", count: 2, ready: 0 }]
            var page = open("playlists", "Playlists.qml", { navListState: { currentIndex: 1 } })
            compare(page.rows[1].type, "section")
            var list = null
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].currentIndex !== undefined && typeof page.children[i].step === "function")
                    list = page.children[i]
            }
            compare(list.currentIndex, 2)
            compare(page.rows[list.currentIndex].label, "New Online Playlist")
            keyClick(Qt.Key_Return)
            verify(keyboardOf(page).visible)
        }

        // Weather's setup screen: with no place, or one it can't use, select
        // opens Weather's settings on Location (SET LOCATION); with no
        // network, it looks again (TRY AGAIN). The file is named as a way
        // too. In a keyboard's names and a pad's.
        function test_weatherSetup_data() {
            var pad = Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" })
            return [{ tag: "missing", reason: "missing", hints: root.keyboardHints, word: "SET LOCATION" },
                    { tag: "not found, a pad", reason: "notfound", hints: pad, word: "SET LOCATION" },
                    { tag: "unreadable", reason: "unreadable", hints: root.keyboardHints, word: "SET LOCATION" },
                    { tag: "network", reason: "network", hints: root.keyboardHints, word: "TRY AGAIN" },
                    { tag: "network, a pad", reason: "network", hints: pad, word: "TRY AGAIN" }]
        }
        function test_weatherSetup(data) {
            root.hints = data.hints
            moduleRoot.moduleId = "com.osdos.weather"
            var page = open("weather", "Setup.qml", { reason: data.reason })
            var footer = ""
            for (var i = 0; i < page.children.length; i++) {
                var item = page.children[i]
                if (typeof item.text === "string" && item.text.indexOf(data.hints.back + ":BACK") === 0)
                    footer = item.text
            }
            compare(footer, data.hints.back + ":BACK " + data.hints.select + ":" + data.word)
            keyClick(Qt.Key_Return)
            if (data.reason === "network") {
                compare(root.replaced, ["Weather.qml"])
                compare(moduleRoot.settingsOpened, [])
            } else {
                compare(moduleRoot.settingsOpened, ["location"])
                compare(root.replaced, [])
            }
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            root.hints = root.keyboardHints
        }

        // With no network, Weather's setup screen looks again by itself,
        // without going back to LOADING: the weather opens once it has come,
        // over a screen saver that came up meanwhile, and what else is wrong
        // shows once it is known. With no place there is nothing to look for.
        function test_weatherSetupLooksAgainByItself() {
            var page = open("weather", "Setup.qml", { reason: "network" })
            var timer = findChild(page, "retryTimer")
            verify(timer.running && timer.repeat)
            compare(timer.interval, 60000)
            timer.interval = 20
            tryVerify(function() { return weatherBackend.starts >= 2 })
            compare(root.replaced, [])
            // Asked, and still nothing: data that has gone, not come.
            weatherBackend.dataChanged()
            compare(root.replaced, [])
            weatherBackend.hasData = true
            weatherBackend.dataChanged()
            weatherBackend.dataChanged()
            compare(root.replaced, ["Weather.qml"])
            compare(root.saversDismissed, 1)

            weatherBackend.hasData = false
            root.replaced = []
            page = open("weather", "Setup.qml", { reason: "network" })
            weatherBackend.locationError("notfound")
            verify(!findChild(page, "retryTimer").running)
            keyClick(Qt.Key_Return)
            compare(moduleRoot.settingsOpened, ["location"])
        }

        // Weather's display: its screens go round in their order, Other
        // Locations before the Almanac once the other places' weather has
        // come. As it comes into the ring, or leaves it, the screen shown
        // stays shown, as it was (the Almanac, not Other Locations in its
        // place); the one that left, shown as it goes, gives way to the
        // first.
        function test_weatherScreenStaysAsOtherLocationsComeAndGo() {
            moduleRoot.moduleId = "com.osdos.weather"
            weatherBackend.hasData = true
            var view = open("weather", "Weather.qml", {})
            var screen = null
            for (var i = 0; i < view.children.length; i++) {
                if (view.children[i].sourceComponent !== undefined)
                    screen = view.children[i]
            }
            var shown = function() {
                var source = String(screen.source)
                return source.substring(source.lastIndexOf("/") + 1)
            }
            compare(view.screens.length, 3)
            compare(shown(), "CurrentConditions.qml")
            keyClick(Qt.Key_Left)
            compare(shown(), "Almanac.qml")
            var almanac = screen.item
            weatherBackend.hasOtherLocations = true
            weatherBackend.dataChanged()
            compare(view.screens.length, 4)
            compare(shown(), "Almanac.qml")
            // The same screen, not made again.
            verify(screen.item === almanac)
            keyClick(Qt.Key_Left)
            compare(shown(), "OtherLocations.qml")
            keyClick(Qt.Key_Left)
            compare(shown(), "ExtendedForecast.qml")
            weatherBackend.dataChanged()
            compare(shown(), "ExtendedForecast.qml")
            keyClick(Qt.Key_Right)
            weatherBackend.hasOtherLocations = false
            weatherBackend.dataChanged()
            compare(view.screens.length, 3)
            compare(shown(), "CurrentConditions.qml")
            keyClick(Qt.Key_Left)
            compare(shown(), "Almanac.qml")
            weatherBackend.hasOtherLocations = true
            weatherBackend.dataChanged()
            weatherBackend.hasOtherLocations = false
            weatherBackend.dataChanged()
            compare(shown(), "Almanac.qml")
        }

        // Other Locations takes up to twelve places, more than its screen
        // holds: they go round in pages of what fits, each row inside the
        // screen, with the page shown. A step with ◄ / ► holds the loop and
        // PAUSED says so; select carries it on and PAUSED goes.
        function test_weatherOtherLocationsPagesAndPause() {
            moduleRoot.moduleId = "com.osdos.weather"
            var places = []
            for (var p = 0; p < 12; p++)
                places.push({ name: "PLACE " + p, condition: "SUNNY", temp: String(p) })
            weatherBackend.otherLocations = places
            weatherBackend.hasOtherLocations = true
            weatherBackend.hasData = true
            var view = open("weather", "Weather.qml", {})
            var screen = null
            for (var i = 0; i < view.children.length; i++) {
                if (view.children[i].sourceComponent !== undefined)
                    screen = view.children[i]
            }
            var paused = findChild(view, "weatherPaused")
            verify(paused)
            verify(!paused.visible)
            keyClick(Qt.Key_Left)
            keyClick(Qt.Key_Left)
            verify(String(screen.source).indexOf("OtherLocations.qml") >= 0)
            verify(paused.visible)
            var others = screen.item
            var rows = findChild(others, "otherLocationsRows")
            var shownRows = function() {
                var out = []
                for (var r = 0; r < rows.children.length; r++) {
                    if (rows.children[r].children.length)
                        out.push(rows.children[r])
                }
                return out
            }
            verify(others.perPage < 12)
            verify(others.pages > 1)
            var first = shownRows()
            compare(first.length, others.perPage)
            compare(first[0].children[0].text, "PLACE 0")
            var last = first[first.length - 1]
            verify(rows.y + last.y + last.height <= others.height)
            compare(findChild(others, "otherLocationsPage").text, "1/" + others.pages)
            others.page = 1
            compare(shownRows()[0].children[0].text, "PLACE " + others.perPage)
            compare(findChild(others, "otherLocationsPage").text, "2/" + others.pages)
            keyClick(Qt.Key_Return)
            verify(!paused.visible)
            weatherBackend.otherLocations = []
            weatherBackend.hasOtherLocations = false
        }

        // Music that can't be reached is said among the status bar's
        // readings, inside the bar, and goes once the music plays.
        function test_weatherSaysItsMusicCantBeReached() {
            moduleRoot.moduleId = "com.osdos.weather"
            weatherBackend.hasData = true
            var view = open("weather", "Weather.qml", {})
            var reading = findChild(view, "weatherReading")
            verify(reading)
            compare(reading.text, "Home")
            weatherBackend.musicProblem = "MUSIC: CAN'T BE REACHED"
            var seen = []
            var bar = reading.parent
            for (var i = 0; i < bar.lines.length; i++) {
                bar._lineIndex = i
                seen.push(reading.text)
                verify(!reading.truncated)
            }
            compare(seen.length, 8)
            compare(seen[0], "Home")
            compare(seen[1], "MUSIC: CAN'T BE REACHED")
            weatherBackend.musicProblem = ""
            compare(bar.lines.indexOf("MUSIC: CAN'T BE REACHED"), -1)
            compare(bar.lines.length, 7)
            weatherBackend.hasData = false
        }

        // A sign-in that failed offers TRY AGAIN on select, which asks
        // again on the page itself: Plex's PIN, a new code from plex.tv;
        // Jellyfin's Quick Connect, a new code from the server. Back still
        // goes back; in a keyboard's names and a pad's.
        function test_signInTryAgain_data() {
            return [{ tag: "plex", module: "plex", view: "PinAuth.qml", hints: root.keyboardHints },
                    { tag: "plex, a pad", module: "plex", view: "PinAuth.qml",
                      hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) },
                    { tag: "jellyfin", module: "jellyfin", view: "QuickConnect.qml", hints: root.keyboardHints },
                    { tag: "jellyfin, a pad", module: "jellyfin", view: "QuickConnect.qml",
                      hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) }]
        }
        function test_signInTryAgain(data) {
            root.hints = data.hints
            var h = data.hints
            var footer = function(page) {
                for (var i = 0; i < page.children.length; i++) {
                    var item = page.children[i]
                    if (typeof item.text === "string" && item.text.indexOf(h.back + ":") === 0)
                        return item.text
                }
                return ""
            }
            var page
            if (data.module === "plex") {
                page = open("plex", data.view, {})
                compare(plexBackend.pinStarts, 1)
                compare(footer(page), h.back + ":BACK")
                plexBackend.errorOccurred("PIN REQUEST FAILED: timeout")
                compare(footer(page), h.back + ":BACK " + h.select + ":TRY AGAIN")
                keyClick(Qt.Key_Return)
                compare(plexBackend.pinStarts, 2)
                compare(page.errorMsg, "")
                compare(footer(page), h.back + ":BACK")
            } else {
                page = open("jellyfin", data.view, { serverUrl: "http://10.0.0.2:8096", code: "123456", secret: "s" })
                compare(footer(page), h.back + ":CANCEL")
                jellyfinBackend.quickConnectFailed("CODE EXPIRED")
                compare(footer(page), h.back + ":BACK " + h.select + ":TRY AGAIN")
                keyClick(Qt.Key_Return)
                compare(jellyfinBackend.signIns, [["quick", "http://10.0.0.2:8096"]])
                jellyfinBackend.quickConnectCodeReady("654321", "t")
                verify(!page.failed)
                compare(page.code, "654321")
                compare(footer(page), h.back + ":CANCEL")
            }
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            root.hints = root.keyboardHints
        }

        // Emby: each field on the keyboard in turn, OK going on to the next;
        // the password masked, SHOW showing it; then Sign In.
        function test_embySignInOnTheKeyboard() {
            var auth = open("emby", "Auth.qml", {})
            keyClick(Qt.Key_Down)          // the server's address
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(auth)
            verify(keyboard.visible)
            compare(keyboard.title, "Server Address")
            typeOn(keyboard, "10.0.0.2:8096")
            okOn(keyboard)
            compare(auth.serverUrl, "http://10.0.0.2:8096")
            compare(auth.focusIndex, 2)
            keyClick(Qt.Key_Return)
            compare(keyboard.title, "Username")
            verify(!keyboard.masked)
            typeOn(keyboard, "Ann")
            okOn(keyboard)
            compare(auth.username, "Ann")
            keyClick(Qt.Key_Return)
            compare(keyboard.title, "Password")
            verify(keyboard.masked)
            typeOn(keyboard, "p[w]\\\"")
            compare(keyboard.rows[keyboard.rows.length - 1][3], "SHOW")
            verify(!keyboard.revealed)
            keyboard.moveTo(keyboard.rows.length - 1, 3)
            keyClick(Qt.Key_Return)
            verify(keyboard.revealed)
            compare(keyboard.rows[keyboard.rows.length - 1][3], "HIDE")
            okOn(keyboard)
            compare(auth.password, "p[w]\\\"")
            compare(auth.focusIndex, 4)
            keyClick(Qt.Key_Return)
            compare(embyBackend.signIns, [["direct", "http://10.0.0.2:8096", "Ann", "p[w]\\\""]])
        }

        // Emby's and Jellyfin's sign-in forms keep what was typed: back from
        // the form and in again finds the server's address and the user
        // name as they were, never the password; the method chosen too.
        function test_signInFormKeepsWhatWasTyped() {
            var auth = open("emby", "Auth.qml", {})
            compare(auth.serverUrl, "")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(auth)
            typeOn(keyboard, "10.0.0.2:8096")
            okOn(keyboard)
            keyClick(Qt.Key_Return)
            typeOn(keyboard, "Ann")
            okOn(keyboard)
            keyClick(Qt.Key_Return)
            typeOn(keyboard, "pw")
            okOn(keyboard)
            compare([auth.serverUrl, auth.username, auth.password], ["http://10.0.0.2:8096", "Ann", "pw"])
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            auth = open("emby", "Auth.qml", {})
            compare([auth.serverUrl, auth.username, auth.password], ["http://10.0.0.2:8096", "Ann", ""])
            // Emby Connect chosen, kept too.
            auth.setMethod(1)
            auth = open("emby", "Auth.qml", {})
            compare(auth.method, 1)

            var jelly = open("jellyfin", "Auth.qml", {})
            compare(jelly.serverUrl, "")
            keyClick(Qt.Key_Return)
            typeOn(keyboardOf(jelly), "10.0.0.3:8096")
            okOn(keyboardOf(jelly))
            jelly = open("jellyfin", "Auth.qml", {})
            compare(jelly.serverUrl, "http://10.0.0.3:8096")
        }

        // The two forms' lists go round their ends, as every list does.
        function test_signInFormWraps() {
            var auth = open("emby", "Auth.qml", {})
            keyClick(Qt.Key_Up)
            compare(auth.focusIndex, auth.idxSubmit)
            keyClick(Qt.Key_Down)
            compare(auth.focusIndex, auth.idxMethod)
            var jelly = open("jellyfin", "Auth.qml", {})
            compare(jelly.focusIndex, 0)
            keyClick(Qt.Key_Up)
            compare(jelly.focusIndex, 1)
            keyClick(Qt.Key_Down)
            compare(jelly.focusIndex, 0)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(jelly.focusIndex, 0)
        }

        // Emby's method row: YOUR SERVER or EMBY CONNECT, the one chosen
        // filled on the row and marked ► once the cursor leaves it; ◄ ►
        // choose and select goes on, as the hint bar says (in a keyboard's
        // names and a pad's); the field is SERVER ADDRESS, as in Settings,
        // and so is Jellyfin's.
        function test_embyMethodRow_data() {
            return [{ tag: "keyboard", hints: root.keyboardHints },
                    { tag: "pad", hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) }]
        }
        function test_embyMethodRow(data) {
            root.hints = data.hints
            var h = data.hints
            var auth = open("emby", "Auth.qml", {})
            var said = function(page, text) {
                return shownTexts(page).filter(function(t) { return t.text === text }).length
            }
            var hint = function(page) {
                return shownTexts(page).filter(function(t) { return t.text.indexOf(h.back + ":BACK") === 0 })
                                       .map(function(t) { return t.text })[0] || ""
            }
            compare(hint(auth), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.change + ":CHOOSE " + h.select + ":NEXT")
            compare(said(auth, "Your Server"), 1)
            compare(said(auth, "Server Address:"), 1)
            keyClick(Qt.Key_Down)
            compare(said(auth, "► Your Server"), 1)
            compare(hint(auth), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.select + ":TYPE")
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Right)
            compare(auth.method, 1)
            keyClick(Qt.Key_Return)
            compare(said(auth, "► Emby Connect"), 1)
            compare(said(auth, "Your Server"), 1)
            var jelly = open("jellyfin", "Auth.qml", {})
            compare(said(jelly, "Server Address:"), 1)
            root.hints = root.keyboardHints
        }

        // Emby's status line: a long error wraps onto as many lines as it
        // needs across the form, none of it cut, and stays above the hint
        // bar, in Standard and in Camcorder's narrower pane.
        function test_embyStatusLineWraps_data() {
            return [{ tag: "standard", framed: false }, { tag: "camcorder", framed: true }]
        }
        function test_embyStatusLineWraps(data) {
            root.framed = data.framed
            var auth = open("emby", "Auth.qml", {})
            var error = "CONNECTION FAILED: Host jellyfin.media.home.internal.mycompanydomain.example.com not found"
            embyBackend.errorOccurred(error)
            var line = shownTexts(auth).filter(function(t) { return t.text === error })[0]
            verify(line !== undefined)
            verify(line.lineCount > 1, "wrapped")
            verify(!line.truncated, "nothing cut")
            var bottom = line.mapToItem(root, 0, line.contentHeight).y
            verify(bottom <= root.sh * 0.85, "above the hint bar: " + bottom)
            root.framed = false
        }

        // The keyboard's signs: every one a keyboard has, SHIFT changing the
        // second row; the mouse moves the box to the key under it; a real
        // keyboard's Delete deletes.
        function test_keyboardSignsMouseAndDelete() {
            var auth = open("jellyfin", "Auth.qml", {})
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(auth)
            var all = []
            for (var lower = 0; lower < 2; lower++) {
                for (var r = 0; r < keyboard.rows.length - 1; r++)
                    all = all.concat(keyboard.rows[r])
                keyboard.shifted = !keyboard.shifted
            }
            for (var code = 33; code < 127; code++)
                verify(all.indexOf(String.fromCharCode(code)) >= 0, "a key for " + String.fromCharCode(code))
            keyboard.shifted = false
            // The mouse over "k", then a click (select): "k" typed.
            keyboard.open("")
            var key = keyboard.keyItem(1, 0)
            verify(key !== null)
            var at = key.mapToItem(keyboard, key.width / 2, key.height / 2)
            keyboard.hoverAt(at.x, at.y)
            compare(keyboard.row, 1)
            compare(keyboard.col, 0)
            keyClick(Qt.Key_Return)
            compare(keyboard.text, "k")
            keyClick(Qt.Key_Delete)
            compare(keyboard.text, "")
        }

        // An air mouse's pointer shakes with the hand that presses the
        // remote's arrows: the box stays where they put it, and select types
        // that key, until the pointer is moved a good way (MousePointer's
        // leads, as Main.qml goes by it).
        function test_keyboardBoxStaysAsThePointerShakes() {
            var auth = open("jellyfin", "Auth.qml", {})
            keyClick(Qt.Key_Return)
            var keyboard = keyboardOf(auth)
            keyboard.open("")
            var pointer = createTemporaryObject(pointerUnderTest, root)
            var over = function(r, c, dx, dy) {
                var key = keyboard.keyItem(r, c)
                var at = key.mapToItem(root, key.width / 2, key.height / 2)
                pointer.moveTo(at.x + dx * root.sw, at.y + dy * root.sh)
                if (pointer.leads)
                    Hover.follow(root, root.Window.activeFocusItem, pointer.x, pointer.y)
            }
            // Leading, before any arrow: the box is under it.
            over(1, 0, 0, 0)
            compare([keyboard.row, keyboard.col], [1, 0])
            // To "l", the pointer still over "k" and shaking.
            keyClick(Qt.Key_Right)
            pointer.arrowPressed()
            over(1, 0, 0.01, -0.01)
            over(1, 0, -0.02, 0.02)
            compare([keyboard.row, keyboard.col], [1, 1])
            keyClick(Qt.Key_Return)
            compare(keyboard.text, "l")
            // Moved on purpose, it leads again, near keys too.
            over(3, 4, 0, 0)
            compare([keyboard.row, keyboard.col], [3, 4])
            over(3, 5, 0, 0)
            compare([keyboard.row, keyboard.col], [3, 5])
            // The first move of all is where the mouse was, not a move.
            pointer = createTemporaryObject(pointerUnderTest, root)
            pointer.arrowPressed()
            over(0, 0, 0, 0)
            verify(!pointer.leads)
            compare([keyboard.row, keyboard.col], [3, 5])
        }

        // Local Files with nothing in its media folder says so, and its hint
        // bar offers back alone: nothing to move to or open. With files, the
        // keys that move and open again.
        function test_localFilesEmptyOffersBackAlone() {
            var findText = function(item, text) {
                if (item.text !== undefined && item.visible && String(item.text).indexOf(text) >= 0)
                    return item
                for (var i = 0; i < item.children.length; i++) {
                    var found = findText(item.children[i], text)
                    if (found)
                        return found
                }
                return null
            }
            moduleRoot.moduleName = "Local Files"
            localFilesBackend.folder = []
            localFilesBackend.pending = false
            var list = open("local_files", "Items.qml", {})
            var bar = findChild(list, "hintBar")
            verify(bar !== null)
            tryVerify(function() { return findText(list, "No items found") !== null }, 1000)
            compare(bar.text, root.hints.back + ":BACK")
            // The media folder named, as it is written.
            compare(findChild(list, "emptyFolder").text, "/films")
            verify(findChild(list, "emptyFolder").visible)
            loader.source = ""
            localFilesBackend.folder = [{ name: "More", path: "/films/More", isFolder: true }]
            list = open("local_files", "Items.qml", {})
            bar = findChild(list, "hintBar")
            tryVerify(function() { return bar.text.indexOf(":OPEN") > 0 }, 1000)
            verify(bar.text.indexOf(":NAVIGATE") > 0)
            compare(findText(list, "No items found"), null)
        }

        // The media folder on a drive pulled out as a folder in it is open,
        // and plugged in again: No items found, back alone in the hints, then
        // its films, the keys moving in them as before.
        function test_localFilesMediaFoldersOwnDrive() {
            var films = [{ name: "More", path: "/films/More", isFolder: true },
                         { name: "A.mkv", path: "/films/A.mkv", isFolder: false }]
            localFilesBackend.folder = films
            var list = open("local_files", "Items.qml", {})
            var bar = findChild(list, "hintBar")
            tryVerify(function() { return bar.text.indexOf(":OPEN") > 0 }, 1000)
            keyClick(Qt.Key_Return)
            localFilesBackend.folder = []
            localFilesBackend.drivesChanged(["/films"])
            verify(findChild(list, "emptyFolder").visible)
            compare(bar.text, root.hints.back + ":BACK")
            localFilesBackend.folder = films
            localFilesBackend.drivesChanged([])
            verify(!findChild(list, "emptyFolder").visible)
            verify(bar.text.indexOf(":OPEN") > 0)
            keyClick(Qt.Key_Down)
            verify(bar.text.indexOf(":PLAY") > 0)
            compare(root.backs, 0)
        }

        // Local Files: Page Up or Channel + plays the folder's next film,
        // Page Down or Channel − the previous one, round the folder's end,
        // its images, playlists, folders and the tree's own entries passed
        // over; the film left is saved where it got to, the next one goes on
        // RECENTLY WATCHED and starts where it was left without asking,
        // unless Resume Playback is Never. Under the video's menu the keys do
        // nothing. A playlist steps through its own entries, in mpv.
        function test_localFilesStepsThroughTheFolder() {
            localFilesBackend.folder = [{ name: "A.mkv", path: "/films/A.mkv", isFolder: false },
                                        { name: "B.mkv", path: "/films/B.mkv", isFolder: false },
                                        { name: "C.mkv", path: "/films/C.mkv", isFolder: false },
                                        { name: "cover.jpg", path: "/films/cover.jpg", isFolder: false },
                                        { name: "list.m3u", path: "/films/list.m3u", isFolder: false },
                                        { name: "More", path: "/films/More", isFolder: true },
                                        { name: "Search", path: "search", isFolder: false }]
            localFilesBackend.positions = { "/films/C.mkv": { pos: 90000, plPos: -1 } }
            appCore.settings = { resume_playback: "ask", shuffle_playback: "no" }
            localFilesBackend.asked = []
            localFilesBackend.pending = false
            var player = open("local_files", "Player.qml", { filePath: "/films/B.mkv", title: "B.mkv" })
            compare(mpvController.urls, ["/films/B.mkv"])
            // The film's folder asked for in the background as it starts.
            compare(localFilesBackend.asked, ["/films"])
            player.lastKnownPositionMs = 120000
            player.lastKnownDurationMs = 600000

            // (The channel keys take the same branch; QTest can't send them.)
            // From the folder as read then: not read on the app's thread.
            var synced = localFilesBackend.synced
            keyClick(Qt.Key_PageUp)
            compare(localFilesBackend.synced, synced)
            compare(mpvController.urls, ["/films/B.mkv", "/films/C.mkv"])
            compare(mpvController.starts[1], 90)
            compare(localFilesBackend.positions["/films/B.mkv"].pos, 120000)
            compare(appCore.lists.recent[0].path, "/films/C.mkv")
            compare(player.filePath, "/films/C.mkv")
            compare(player.itemTitle, "C.mkv")
            // Where C was asked to start, until mpv says otherwise.
            compare(player.lastKnownPositionMs, 90000)
            verify(!promptOf(player).visible)
            // Saved where mpv is this moment, not where its last report to
            // the views (every quarter second) said.
            player.lastKnownPositionMs = 95000
            mpvController.position = 95240
            keyClick(Qt.Key_PageUp)
            mpvController.position = 0
            compare(localFilesBackend.positions["/films/C.mkv"].pos, 95240)
            compare(mpvController.urls[2], "/films/A.mkv")
            keyClick(Qt.Key_PageDown)
            compare(mpvController.urls[3], "/films/C.mkv")
            keyClick(Qt.Key_PageDown)
            compare(mpvController.urls[4], "/films/B.mkv")
            compare(mpvController.starts[4], 120)
            // Under the video's menu: nothing.
            player.openMenu()
            keyClick(Qt.Key_PageUp)
            compare(mpvController.urls.length, 5)
            keyClick(Qt.Key_Escape)

            // Never resuming, the next film starts from its beginning.
            appCore.settings = { resume_playback: "no", shuffle_playback: "no" }
            open("local_files", "Player.qml", { filePath: "/films/B.mkv", title: "B.mkv" })
            var n = mpvController.urls.length
            keyClick(Qt.Key_PageUp)
            compare(mpvController.urls[n], "/films/C.mkv")
            compare(mpvController.starts[n], 0)

            // A playlist steps through its own entries, in mpv.
            open("local_files", "Player.qml", { filePath: "/films/list.m3u", title: "list.m3u" })
            n = mpvController.urls.length
            keyClick(Qt.Key_PageUp)
            keyClick(Qt.Key_PageDown)
            compare(mpvController.urls.length, n)
            compare(mpvController.keys, ["CHANNEL_UP", "CHANNEL_DOWN"])
        }

        // The Playlists module's player: the same keys step through the list,
        // in mpv.
        function test_playlistsPlayerStepsThroughTheList() {
            open("playlists", "Player.qml", { playlistId: "p1", name: "Night", startMs: 0, plPos: 0 })
            keyClick(Qt.Key_PageUp)
            keyClick(Qt.Key_PageDown)
            compare(mpvController.keys, ["CHANNEL_UP", "CHANNEL_DOWN"])
        }

        // The keys a player sends on to mpv as its video plays, by mpv's
        // names (views/Components/MpvKeys.js): back as ESC (a remote's Back
        // too) and Backspace as BS, the arrows, play/pause and select; the
        // channel keys and the page keys only for a player that asks for
        // them, which sends them once per press.
        function test_mpvKeysTable() {
            var keys = [Qt.Key_Escape, Qt.Key_Back, Qt.Key_Backspace, Qt.Key_Up, Qt.Key_Down,
                        Qt.Key_Left, Qt.Key_Right, Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter]
            var names = ["ESC", "ESC", "BS", "UP", "DOWN", "LEFT", "RIGHT", "SPACE", "ENTER", "ENTER"]
            for (var i = 0; i < keys.length; i++) {
                compare(MpvKeys.name(keys[i]), names[i])
                compare(MpvKeys.name(keys[i], true), names[i])
            }
            var channels = [Qt.Key_PageUp, Qt.Key_ChannelUp, Qt.Key_PageDown, Qt.Key_ChannelDown]
            var channelNames = ["CHANNEL_UP", "CHANNEL_UP", "CHANNEL_DOWN", "CHANNEL_DOWN"]
            for (var c = 0; c < channels.length; c++) {
                compare(MpvKeys.name(channels[c]), "")
                compare(MpvKeys.name(channels[c], true), channelNames[c])
                verify(MpvKeys.isChannel(channelNames[c]))
            }
            verify(!MpvKeys.isChannel("UP"))
            compare(MpvKeys.name(Qt.Key_A, true), "")
            compare(MpvKeys.name(Qt.Key_Q), "")
        }

        // Where a session is (views/Components/PlayerSession.qml), on its
        // own: where begin() asked it to start until mpv says otherwise, the
        // point zeroed only as mpv goes on to another of the playlist's
        // videos; a player that plays no playlist leaves the video mpv is on
        // alone. (The stand-in's positionChanged and durationChanged carry
        // nothing, so the session is told them as MpvController tells it.)
        Component {
            id: lonelySession
            PlayerSession {}
        }
        function test_playerSessionFollowsMpv() {
            var session = createTemporaryObject(lonelySession, root, { followsPlaylist: true })
            session.begin(90000, 2)
            compare([session.startMs, session.positionMs, session.playlistPos], [90000, 90000, 2])
            verify(!session.started)
            // The video it was started at: the point stays.
            mpvController.playlistPosChanged(2)
            compare(session.positionMs, 90000)
            session.mpv.onPositionChanged(0)
            verify(!session.started)
            session.mpv.onPositionChanged(95000)
            session.mpv.onDurationChanged(600000)
            verify(session.started)
            compare([session.positionMs, session.durationMs], [95000, 600000])
            // On to the next: it is at nothing yet.
            mpvController.playlistPosChanged(3)
            compare([session.positionMs, session.playlistPos], [0, 3])
            // A list started at its first video (-1) is at its first.
            session.begin(30000)
            compare(session.playlistPos, -1)
            mpvController.playlistPosChanged(0)
            compare([session.positionMs, session.playlistPos], [30000, 0])

            // Begun at its third video, mpv says 0 while it reads the list,
            // the playlist's own file: the point and the place stay, and once
            // it is there the list goes on, and round to its first, as ever.
            session.begin(90000, 2)
            mpvController.playlistPosChanged(0)
            compare([session.positionMs, session.playlistPos], [90000, 2])
            mpvController.playlistPosChanged(2)
            compare([session.positionMs, session.playlistPos], [90000, 2])
            session.mpv.onPositionChanged(95000)
            mpvController.playlistPosChanged(0)
            compare([session.positionMs, session.playlistPos], [0, 0])
            // One whose third video is gone plays from its first after all.
            session.begin(90000, 2)
            mpvController.playlistPosChanged(0)
            session.mpv.onPositionChanged(4000)
            compare([session.positionMs, session.playlistPos], [4000, 0])

            var single = createTemporaryObject(lonelySession, root)
            single.begin(30000)
            mpvController.playlistPosChanged(1)
            compare([single.positionMs, single.playlistPos], [30000, -1])
            // Its end for the menu opens the menu; no other end does.
            var asked = 0
            single.menuRequested.connect(function() { asked++ })
            single.end("menu")
            compare(asked, 1)
        }

        // An entry on FAVORITES and Play at Startup (EntryFavorites.js), as
        // an entry's options and a video's menu offer them: the startup
        // favourite put on FAVORITES too, and taken off at startup as it
        // goes off FAVORITES; named by its title, else its name.
        function test_entryFavorites() {
            var core = {
                favorites: [], startup: "", writable: true,
                get_list: function(id, list) { return this.favorites },
                list_contains: function(id, list, path) {
                    return this.favorites.some(function(e) { return e.path === path })
                },
                add_to_list: function(id, list, entry, max) {
                    if (this.writable)
                        this.favorites = this.favorites.concat([entry])
                    return this.writable
                },
                remove_from_list: function(id, list, path) {
                    if (this.writable)
                        this.favorites = this.favorites.filter(function(e) { return e.path !== path })
                    return this.writable
                },
                get_setting: function(id, key) { return this.startup },
                save_setting: function(id, key, value) { this.startup = value }
            }
            var film = { name: "B.mkv", path: "/films/B.mkv", isFolder: false }
            var talk = { name: "A Talk.mp4", title: "A Talk", path: "video/abc123" }
            compare(EntryFavorites.choices(false, false).map(function(c) { return c.label + ":" + c.action }),
                    ["Add to Favorites:favorite", "Play at Startup:startup"])
            compare(EntryFavorites.choices(true, true).map(function(c) { return c.label }),
                    ["Remove from Favorites", "Don't Play at Startup"])

            compare(EntryFavorites.toggle(core, "m", film, "favorite"), null)
            verify(EntryFavorites.isFavorite(core, "m", film))
            verify(!EntryFavorites.isAtStartup(core, "m", film))
            // Already a favourite: nothing more on FAVORITES.
            compare(EntryFavorites.toggle(core, "m", film, "startup"), null)
            compare(core.favorites, [film])
            compare(core.startup, { module: "m", path: "/films/B.mkv", name: "B.mkv" })
            verify(EntryFavorites.isAtStartup(core, "m", film))
            verify(!EntryFavorites.isAtStartup(core, "other", film))
            // Off FAVORITES, and so off at startup.
            compare(EntryFavorites.toggle(core, "m", film, "favorite"), null)
            compare([core.favorites.length, core.startup], [0, ""])

            // Played at startup from FAVORITES: it goes there too.
            compare(EntryFavorites.toggle(core, "m", talk, "startup"), null)
            compare(core.favorites, [talk])
            compare(core.startup.name, "A Talk")
            compare(EntryFavorites.toggle(core, "m", talk, "startup"), null)
            compare(core.startup, "")
            compare(core.favorites, [talk])

            // FAVORITES full: one more is refused, by either line, with none
            // of those on them pushed off and the startup favourite as it
            // was; one that is on them can still be played at startup, and
            // taken off.
            for (var i = core.favorites.length; i < 100; i++)
                core.favorites = core.favorites.concat([{ name: "F" + i, path: "f/" + i }])
            var full = core.favorites
            EntryFavorites.toggle(core, "m", talk, "startup")
            for (var action of ["favorite", "startup"]) {
                var refused = EntryFavorites.toggle(core, "m", film, action)
                compare(refused.title, "Favorites are full")
                compare(refused.text, "100 at most: take one off to add another")
                compare(core.favorites, full)
                compare(core.startup.path, talk.path)
            }
            compare(EntryFavorites.toggle(core, "m", full[50], "startup"), null)
            compare(core.startup.path, full[50].path)
            compare(EntryFavorites.toggle(core, "m", full[50], "favorite"), null)
            compare(core.favorites.length, 99)
            compare(EntryFavorites.toggle(core, "m", film, "favorite"), null)
            compare(core.favorites.length, 100)

            // A list that can't be written says so, and changes nothing.
            core.writable = false
            compare(EntryFavorites.toggle(core, "m", film, "favorite").title, "Not saved")
            core.favorites = []
            compare(EntryFavorites.toggle(core, "m", film, "startup").title, "Not saved")
            compare(core.startup, "")
        }

        // Full FAVORITES, from a video's own menu: said over it, the menu
        // under it again once that is read.
        function test_aVideosMenuSaysFavoritesAreFull_data() {
            return [{ tag: "youtube", module: "youtube",
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } } },
                    { tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" } }]
        }
        function test_aVideosMenuSaysFavoritesAreFull(data) {
            var full = []
            for (var i = 0; i < 100; i++)
                full.push({ name: "F" + i, path: "f/" + i })
            appCore.lists = { favorites: full }
            var player = open(data.module, "Player.qml", data.params)
            var refusal = findChild(player, "menuRefusal")
            verify(refusal !== null)
            var menu = refusal.parent
            menu.actions = player.menuActions()
            menu.open("A video")
            var line = function() { return menu.rows.findIndex(function(row) { return row.action === "favorite" }) }
            compare(menu.rows[line()].label, "Add to Favorites")
            for (var step = 0; step < line() - 1; step++)
                keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            verify(refusal.visible)
            compare(refusal.promptText, "Favorites are full")
            compare(appCore.lists.favorites, full)
            keyClick(Qt.Key_Escape)
            verify(!refusal.visible)
            verify(menu.visible)
            appCore.lists = { favorites: full.slice(1) }
            keyClick(Qt.Key_Return)
            verify(!refusal.visible)
            compare(appCore.lists.favorites.length, 100)
            compare(menu.rows[line()].label, "Remove from Favorites")
            appCore.lists = ({})
        }

        // Every player sends mpv the same keys through that one table as
        // its video plays: Plex's and its live channels', Jellyfin's,
        // Emby's, Local Files', YouTube's, the NFC Reader's, Playlists' and
        // Ambient Mode's. Of them only Playlists' takes the page keys to
        // mpv (Local Files' step through the folder, its own way); a key
        // mpv doesn't take isn't sent.
        function test_playersSendMpvTheSameKeys_data() {
            var server = { streamUrl: "http://server/stream", itemId: "e1", mediaSourceId: "e1", title: "Episode 1" }
            return [{ tag: "plex", module: "plex",
                      params: { streamUrl: "http://plex/10", plexToken: "token", ratingKey: "10",
                                partKey: "/library/parts/10", title: "Episode 1" } },
                    { tag: "plex, a live channel", module: "plex", view: "LivePlayer.qml",
                      params: { channel: { channelId: "c5", number: "5", title: "News" } } },
                    { tag: "jellyfin", module: "jellyfin", params: server },
                    { tag: "emby", module: "emby", params: server },
                    { tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" } },
                    { tag: "youtube", module: "youtube",
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } } },
                    { tag: "nfc_reader", module: "nfc_reader", params: { videoPath: "/films/A.mkv", title: "A" } },
                    { tag: "playlists", module: "playlists", params: { playlistId: "p1" }, channels: true },
                    { tag: "ambient_mode", module: "ambient_mode", params: { videoPath: "/ambient/Fireplace.mp4" } }]
        }
        function test_playersSendMpvTheSameKeys(data) {
            open(data.module, data.view || "Player.qml", data.params)
            if (data.view === "LivePlayer.qml")
                plexBackend.streamUrlReady("http://plex/live/c5.m3u8", "token")
            compare(mpvController.loads, 1)
            for (var key of [Qt.Key_Escape, Qt.Key_Back, Qt.Key_Backspace, Qt.Key_Up, Qt.Key_Down, Qt.Key_Left,
                             Qt.Key_Right, Qt.Key_Space, Qt.Key_Return, Qt.Key_Enter, Qt.Key_PageUp, Qt.Key_A])
                keyClick(key)
            compare(mpvController.keys, ["ESC", "ESC", "BS", "UP", "DOWN", "LEFT", "RIGHT", "SPACE", "ENTER", "ENTER"]
                                        .concat(data.channels ? ["CHANNEL_UP"] : []))
            compare(mpvController.loads, 1)
        }

        // A video with a resume point, Resume Playback on Ask: every player
        // asks the same way (ChoiceOverlay), the cursor on resuming. ▲ from
        // the first answer goes round to the last and ▼ from the last to the
        // first; select on the last starts from the beginning (Local Files'
        // playlist: shuffled), on the first where it was left. Back leaves
        // the player with nothing played, Jellyfin and Emby reporting the
        // playback stopped. None of the question's keys reach mpv.
        function test_resumeQuestionGoesRound_data() {
            var server = { streamUrl: "http://server/stream", itemId: "e1", mediaSourceId: "e1",
                           title: "Episode 1", viewOffset: 90000 }
            return [{ tag: "plex", module: "plex", about: "Episode 1", resume: "Resume from 1:30",
                      params: { streamUrl: "http://plex/10", plexToken: "token", ratingKey: "10",
                                partKey: "/library/parts/10", title: "Episode 1", viewOffset: 90000 } },
                    { tag: "jellyfin", module: "jellyfin", params: server, about: "Episode 1",
                      resume: "Resume from 1:30", reportsBack: true },
                    { tag: "emby", module: "emby", params: server, about: "Episode 1",
                      resume: "Resume from 1:30", reportsBack: true },
                    { tag: "youtube", module: "youtube", about: "A Talk", resume: "Resume from 1:30",
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } } },
                    { tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" },
                      about: "B", resume: "Resume from 1:30" },
                    { tag: "local_files, a playlist to shuffle", module: "local_files", shuffle: "ask",
                      params: { filePath: "/films/list.m3u", title: "list.m3u" }, question: "Start playback?",
                      about: "list", resume: "Resume video 3 at 1:30", answers: 3 },
                    { tag: "nfc_reader", module: "nfc_reader", params: { videoPath: "/films/A.mkv", title: "A" },
                      about: "A", resume: "Resume from 1:30" },
                    { tag: "playlists", module: "playlists", params: { playlistId: "p1" },
                      about: "Night", resume: "Resume video 3 at 1:30" }]
        }
        function test_resumeQuestionGoesRound(data) {
            appCore.settings = { resume_playback: "ask", shuffle_playback: data.shuffle || "no" }
            localFilesBackend.positions = { "/films/B.mkv": { pos: 90000, plPos: -1 },
                                            "/films/list.m3u": { pos: 90000, plPos: 2 } }
            youtubeBackend.saved = { pos: 90000 }
            nfcReaderBackend.saved = { pos: 90000, plPos: -1 }
            playlistsBackend.resumeIndex = 2
            playlistsBackend.resumeMs = 90000
            var answers = data.answers || 2

            var prompt = promptOf(open(data.module, "Player.qml", data.params))
            verify(prompt.visible)
            compare(prompt.promptText, data.question || "Resume playback?")
            compare(prompt.subtitleText, data.about)
            compare(prompt.choices.length, answers)
            compare(prompt.choices[0].label, data.resume)
            compare(prompt.choices[1].label, "Start from the beginning")
            compare(prompt.choiceIndex, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.loads, 0)
            if (data.reportsBack)
                compare((data.module === "emby" ? embyBackend : jellyfinBackend).stops, 1)

            prompt = promptOf(open(data.module, "Player.qml", data.params))
            keyClick(Qt.Key_Up)
            compare(prompt.choiceIndex, answers - 1)
            keyClick(Qt.Key_Down)
            compare(prompt.choiceIndex, 0)
            for (var i = 1; i < answers; i++)
                keyClick(Qt.Key_Down)
            compare(prompt.choiceIndex, answers - 1)
            keyClick(Qt.Key_Down)
            compare(prompt.choiceIndex, 0)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            verify(!prompt.visible)
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], 0)

            prompt = promptOf(open(data.module, "Player.qml", data.params))
            keyClick(Qt.Key_Return)
            verify(!prompt.visible)
            compare(mpvController.loads, 2)
            compare(mpvController.starts[1], 90)
            compare(mpvController.keys, [])
            compare(root.backs, 1)
        }

        // Resume Playback, as each module saves it: Ask asks where to start
        // a video with a resume point, Always starts it there, Never from
        // the beginning, without asking. Plex, Local Files and the NFC
        // Reader save ask / yes / no, Jellyfin and Emby ask / always /
        // never, YouTube Ask / Always / Never.
        function test_resumePlaybackFollowsItsSetting_data() {
            var server = { streamUrl: "http://server/stream", itemId: "e1", mediaSourceId: "e1",
                           title: "Episode 1", viewOffset: 90000 }
            var players = [{ module: "plex", saved: ["ask", "yes", "no"],
                             params: { streamUrl: "http://plex/10", plexToken: "token", ratingKey: "10",
                                       partKey: "/library/parts/10", title: "Episode 1", viewOffset: 90000 } },
                           { module: "jellyfin", saved: ["ask", "always", "never"], params: server },
                           { module: "emby", saved: ["ask", "always", "never"], params: server },
                           { module: "youtube", saved: ["Ask", "Always", "Never"],
                             params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123",
                                               title: "A Talk" } } },
                           { module: "local_files", saved: ["ask", "yes", "no"],
                             params: { filePath: "/films/B.mkv", title: "B.mkv" } },
                           { module: "nfc_reader", saved: ["ask", "yes", "no"],
                             params: { videoPath: "/films/A.mkv", title: "A" } }]
            var rows = []
            for (var p of players) {
                rows.push({ tag: p.module + ", Ask", module: p.module, params: p.params, saved: p.saved[0], asks: true })
                rows.push({ tag: p.module + ", Always", module: p.module, params: p.params, saved: p.saved[1], start: 90 })
                rows.push({ tag: p.module + ", Never", module: p.module, params: p.params, saved: p.saved[2], start: 0 })
            }
            return rows
        }
        function test_resumePlaybackFollowsItsSetting(data) {
            appCore.settings = { resume_playback: data.saved, shuffle_playback: "no" }
            localFilesBackend.positions = { "/films/B.mkv": { pos: 90000, plPos: -1 } }
            youtubeBackend.saved = { pos: 90000 }
            nfcReaderBackend.saved = { pos: 90000, plPos: -1 }

            var prompt = promptOf(open(data.module, "Player.qml", data.params))
            compare(prompt.visible, !!data.asks)
            if (data.asks) {
                compare(mpvController.loads, 0)
                return
            }
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], data.start)
        }

        // A video still playing behind the menus, chosen again (the main
        // menu's row, or the same video in its module): its player takes the
        // session back where it is (takeBack), not from what it saved as back
        // left it, which says nothing of a video's first seconds or its end.
        // Left with Browse instead (none behind the menus), it starts again
        // where it was saved, without asking.
        function test_aVideoBehindTheMenusIsTakenBack_data() {
            var talk = { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" }
            return [{ tag: "youtube", module: "youtube", params: { item: talk },
                      note: { module: "com.osdos.youtube", params: { item: talk } } },
                    { tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" },
                      note: { module: "com.osdos.local_files", params: { filePath: "/films/B.mkv" }, plPos: -1,
                              shuffle: false } },
                    { tag: "playlists", module: "playlists", params: { playlistId: "p1" },
                      note: { module: "com.osdos.playlists", params: { playlistId: "p1", plPos: -1,
                                                                       prepared: { file: "/data/p1.m3u", count: 2 } } } }]
        }
        function test_aVideoBehindTheMenusIsTakenBack(data) {
            appCore.settings = { resume_playback: "ask", shuffle_playback: "no" }
            localFilesBackend.positions = { "/films/B.mkv": { pos: 90000, plPos: -1 } }
            youtubeBackend.saved = { pos: 90000 }
            root.takeBackNote = data.note
            root.videoBehind = true
            mpvController.background = true
            var player = open(data.module, "Player.qml", data.params)
            compare(mpvController.takeBacks, 1)
            compare(mpvController.loads, 0)
            verify(!promptOf(player).visible)
            verify(player.playbackStarted)

            // Left with Browse: started again where it was saved.
            if (data.module === "playlists")
                return
            root.videoBehind = false
            mpvController.background = false
            open(data.module, "Player.qml", data.params)
            compare(mpvController.takeBacks, 1)
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], 90)
        }

        // Back before the first picture, an mpv process having the screen:
        // the video ends for its player's menu, and closing the menu starts
        // it again where it was asked to start, at the playlist's video, its
        // resume point kept, not from the beginning. mpv saying it is at
        // that video changes nothing; only another video starts at nothing.
        function test_backBeforeThePictureKeepsTheResumePoint_data() {
            return [{ tag: "youtube", module: "youtube", settings: { resume_playback: "Always" },
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } } },
                    { tag: "local_files", module: "local_files", settings: { resume_playback: "yes", shuffle_playback: "no" },
                      params: { filePath: "/films/B.mkv", title: "B.mkv" } },
                    { tag: "local_files, a playlist", module: "local_files", playlist: true,
                      settings: { resume_playback: "yes", shuffle_playback: "no" },
                      params: { filePath: "/films/list.m3u", title: "list.m3u" } },
                    { tag: "playlists", module: "playlists", playlist: true, settings: {},
                      params: { playlistId: "p1" } },
                    { tag: "playlists, still reading the list", module: "playlists", playlist: true, reading: true,
                      settings: {}, params: { playlistId: "p1" } }]
        }
        function test_backBeforeThePictureKeepsTheResumePoint(data) {
            appCore.settings = data.settings
            localFilesBackend.positions = { "/films/B.mkv": { pos: 90000, plPos: -1 },
                                            "/films/list.m3u": { pos: 90000, plPos: 2 } }
            youtubeBackend.saved = { pos: 90000 }
            playlistsBackend.resumeIndex = 2
            playlistsBackend.resumeMs = 90000
            var player = open(data.module, "Player.qml", data.params)
            if (data.module === "playlists")
                keyClick(Qt.Key_Return)   // Resume video 3 at 1:30
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], 90)
            if (data.playlist) {
                compare(mpvController.playlistStarts[0], 2)
                // 0 while mpv reads the list, whose file it is then on.
                mpvController.playlistPosChanged(0)
                if (!data.reading)
                    mpvController.playlistPosChanged(2)
            }
            mpvController.playbackEnded(0, 0, "menu")
            if (data.module === "local_files")
                compare(localFilesBackend.positions[data.params.filePath].pos, 90000)
            if (data.module === "playlists")
                compare(playlistsBackend.saves, [[2, 90000]])
            player.backToVideo()
            compare(mpvController.loads, 2)
            compare(mpvController.starts[1], 90)
            if (data.playlist) {
                compare(mpvController.playlistStarts[1], 2)
                if (data.module === "local_files")
                    compare(localFilesBackend.positions[data.params.filePath].plPos, 2)
                // On to the next video: it is at nothing yet.
                mpvController.playlistPosChanged(3)
                compare(player.lastKnownPositionMs, 0)
                compare(player.lastKnownPlaylistPos, 3)
            }
        }

        // A card's playlist resumed at its third video at 12:00 (the NFC
        // Reader's player, which has no menu): back before the first
        // picture, mpv already saying it is at that video, saves that video
        // and that point, not the video alone at nothing; so does RETRY's
        // start after a failure.
        function test_nfcReaderBackBeforeThePictureKeepsTheResumePoint() {
            appCore.settings = { resume_playback: "yes" }
            nfcReaderBackend.saved = { pos: 720000, plPos: 2 }
            var player = open("nfc_reader", "Player.qml", { videoPath: "/films/list.m3u", title: "List" })
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], 720)
            compare(mpvController.playlistStarts[0], 2)
            mpvController.playlistPosChanged(0)   // reading the list
            mpvController.playlistPosChanged(2)
            compare(player.lastKnownPositionMs, 720000)
            mpvController.playbackEnded(0, 0, "quit")
            compare(nfcReaderBackend.saves, [[720000, 2]])
            compare(root.backs, 1)

            player = open("nfc_reader", "Player.qml", { videoPath: "/films/list.m3u", title: "List" })
            mpvController.playbackEnded(0, 0, "failed")
            verify(noticeOf(player).visible)
            keyClick(Qt.Key_Return)   // RETRY
            compare(mpvController.loads, 3)
            compare(mpvController.starts[2], 720)
            compare(mpvController.playlistStarts[2], 2)
            mpvController.playbackEnded(0, 0, "quit")
            compare(nfcReaderBackend.saves, [[720000, 2], [720000, 2]])
        }

        // A Local Files playlist played shuffled: its places are in an order
        // only that session had, so it saves none (the one kept for the file
        // stays as it was), and starting again after the menu, or RETRY,
        // shuffles it afresh from the start.
        // Local Files' and Playlists' Loop Playback as it is saved: true or
        // false, or an older config's "ON" or "OFF", which is off.
        function test_loopPlaybackAsSaved_data() {
            return [{ tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" } },
                    { tag: "playlists", module: "playlists", params: { playlistId: "p1" } }]
        }
        function test_loopPlaybackAsSaved(data) {
            var saved = [true, false, "ON", "OFF", undefined]
            for (var i = 0; i < saved.length; i++) {
                appCore.settings = { resume_playback: "no", shuffle_playback: "no", loop_playback: saved[i] }
                playlistsBackend.resumeIndex = -1
                playlistsBackend.resumeMs = 0
                open(data.module, "Player.qml", data.params)
            }
            compare(mpvController.loops, [true, false, true, false, false])
        }

        function test_aShuffledPlaylistKeepsNoPlace() {
            appCore.settings = { resume_playback: "ask", shuffle_playback: "yes" }
            localFilesBackend.positions = { "/films/list.m3u": { pos: 90000, plPos: 2 } }
            var player = open("local_files", "Player.qml", { filePath: "/films/list.m3u", title: "list.m3u" })
            compare(mpvController.shuffles, [true])
            mpvController.playlistPosChanged(4)
            player.lastKnownPositionMs = 30000
            mpvController.playbackEnded(30000, 60000, "menu")
            compare(localFilesBackend.positions["/films/list.m3u"], { pos: 90000, plPos: 2 })
            player.backToVideo()
            compare(mpvController.shuffles, [true, true])
            compare(mpvController.starts[1], 0)
            compare(mpvController.playlistStarts[1], -1)
            mpvController.playbackEnded(0, 0, "failed")
            var notice = noticeOf(player)
            verify(notice.visible)
            keyClick(Qt.Key_Return)
            compare(mpvController.shuffles, [true, true, true])
            compare(mpvController.starts[2], 0)
            compare(mpvController.playlistStarts[2], -1)
            mpvController.playlistPosChanged(1)
            mpvController.playbackEnded(20000, 60000, "stopped")
            compare(localFilesBackend.positions["/films/list.m3u"], { pos: 90000, plPos: 2 })
        }

        // A Local Files playlist left at its third video with no time in it
        // (a slideshow's pictures have none, or it stopped as the video
        // began) resumes there: asked, always, and at startup.
        function test_aPlaylistResumesAtItsVideoWithNoTime_data() {
            return [{ tag: "asked", settings: { resume_playback: "ask", shuffle_playback: "no" }, asks: true },
                    { tag: "always", settings: { resume_playback: "yes", shuffle_playback: "no" } },
                    { tag: "at startup", settings: { resume_playback: "ask", shuffle_playback: "no" }, startup: true }]
        }
        function test_aPlaylistResumesAtItsVideoWithNoTime(data) {
            appCore.settings = data.settings
            localFilesBackend.positions = { "/films/list.m3u": { pos: 0, plPos: 2 } }
            var player = open("local_files", "Player.qml", { filePath: "/films/list.m3u", title: "list.m3u",
                                                            startup: !!data.startup })
            if (data.asks) {
                var prompt = promptOf(player)
                verify(prompt.visible)
                compare(prompt.choices[0].label, "Resume video 3 at 0:00")
                keyClick(Qt.Key_Return)
            }
            compare(mpvController.loads, 1)
            compare(mpvController.starts[0], 0)
            compare(mpvController.playlistStarts[0], 2)
        }

        // A video's own menu (PlayerMenu) in every player that has one: its
        // two ways out first, under the cursor as it opens, each with its
        // help, then a gap the cursor passes over, then the settings, then
        // the player's own lines. The same rows with Transparent Background
        // on (a video behind the menus) and off; only BACK TO's help says
        // which. The hint bar names CHANGE on a setting alone and SELECT on
        // an action alone, in a keyboard's names and a pad's.
        function test_playerMenu_data() {
            var talk = { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" }
            var rows = []
            for (var module of ["youtube", "local_files", "playlists"]) {
                for (var behind of [false, true]) {
                    for (var pad of [false, true]) {
                        rows.push({ tag: module + (behind ? ", behind the menus" : ", ended for it") + (pad ? ", a pad" : ""),
                                    module: module, behind: behind, pad: pad,
                                    params: module === "youtube" ? { item: talk }
                                          : module === "local_files" ? { filePath: "/films/B.mkv", title: "B.mkv" }
                                          : { playlistId: "p1" },
                                    own: module === "youtube" ? ["Add to Favorites", "Play at Startup", "Save to Watch Later"]
                                       : module === "local_files" ? ["Add to Favorites", "Play at Startup"] : [] })
                    }
                }
            }
            return rows
        }
        function test_playerMenu(data) {
            appCore.settings = { resume_playback: "no", shuffle_playback: "no" }
            appCore.schema = [{ key: "video_scaling", label: "Scaling", type: "list_single",
                                options: ["Default", "Fit"], default: "Default" }]
            playlistsBackend.resumeIndex = -1
            moduleRoot.moduleName = data.module === "youtube" ? "YouTube"
                                  : data.module === "local_files" ? "Local Files" : "Playlists"
            if (data.pad)
                root.hints = Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" })
            var h = root.hints
            var player = open(data.module, "Player.qml", data.params)
            mpvController.videoActive = data.behind
            player.openMenu()
            var menu = null
            for (var i = 0; i < player.children.length; i++) {
                if (typeof player.children[i].exits === "function")
                    menu = player.children[i]
            }
            verify(menu !== null && menu.visible)
            var name = moduleRoot.moduleName
            compare(menu.rows.map(function(r) { return r.label || "" }),
                    ["Back to " + name, "Stop, to Main Menu", "", "Scaling"].concat(data.own))
            compare(menu.rows[2].gap, true)
            // A name ending in s takes the apostrophe alone.
            var owner = { youtube: "YouTube's", local_files: "Local Files'", playlists: "Playlists'" }[data.module]
            compare(menu.rows[0].description, data.behind ? "To " + owner + " lists, the video playing on behind them"
                                                          : "To " + owner + " lists. The video stops where it is")
            compare(menu.rows[1].description, "Ends the video and goes to the main menu")
            var hintBar = function() {
                for (var j = 0; j < menu.children.length; j++) {
                    var item = menu.children[j]
                    if (typeof item.text === "string" && item.text.indexOf(":VIDEO") >= 0)
                        return item.text
                }
                return ""
            }
            var list = null
            for (var k = 0; k < menu.children.length; k++) {
                if (menu.children[k].currentIndex !== undefined && typeof menu.children[k].step === "function")
                    list = menu.children[k]
            }
            compare(list.currentIndex, 0)
            compare(hintBar(), h.back + ":VIDEO " + h.navigate + ":NAVIGATE " + h.select + ":SELECT")
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, 1)
            compare(hintBar(), h.back + ":VIDEO " + h.navigate + ":NAVIGATE " + h.select + ":SELECT")
            // Over the gap to the first setting.
            keyClick(Qt.Key_Down)
            compare(list.currentIndex, 3)
            compare(hintBar(), h.back + ":VIDEO " + h.navigate + ":NAVIGATE " + h.change + ":CHANGE")
            keyClick(Qt.Key_Up)
            compare(list.currentIndex, 1)
            // ◄ ► on a way out change nothing.
            keyClick(Qt.Key_Right)
            compare(list.currentIndex, 1)
            verify(menu.visible)
            // STOP, TO MAIN MENU leaves the module, the video stopped first
            // where one plays.
            keyClick(Qt.Key_Return)
            verify(!menu.visible)
            if (data.behind) {
                compare(root.leaves, 0)
                mpvController.videoActive = false
                mpvController.playbackEnded(5000, 60000, "stopped")
            }
            compare(root.leaves, 1)
        }

        // STOP, TO MAIN MENU in a player's menu (YouTube's, Local Files',
        // Playlists'): the video stopped, then the module left at once for
        // the main menu (the router's leaveModule), not one view back; with
        // no video left playing, the module left there and then.
        function test_closeVideoLeavesTheModule_data() {
            return [{ tag: "youtube", module: "youtube",
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } } },
                    { tag: "local_files", module: "local_files", params: { filePath: "/films/B.mkv", title: "B.mkv" } },
                    { tag: "playlists", module: "playlists", params: { playlistId: "p1" } }]
        }
        function test_closeVideoLeavesTheModule(data) {
            var player = open(data.module, "Player.qml", data.params)
            compare(mpvController.loads, 1)
            mpvController.videoActive = true
            player.menuAction("close")
            compare(root.leaves, 0)
            mpvController.videoActive = false
            mpvController.playbackEnded(5000, 60000, "stopped")
            compare(root.leaves, 1)
            compare(root.backs, 0)

            player = open(data.module, "Player.qml", data.params)
            player.menuAction("close")
            compare(root.leaves, 2)
            compare(root.backs, 0)
        }

        // A video that fails to start while its menu is up (back over the
        // loading screen): the menu gives way to the reason, and RETRY plays
        // it with the menu gone, not under it.
        function test_aFailureTakesTheMenuDown_data() { return test_closeVideoLeavesTheModule_data() }
        function test_aFailureTakesTheMenuDown(data) {
            var player = open(data.module, "Player.qml", data.params)
            player.openMenu()
            var menu = null
            for (var i = 0; i < player.children.length; i++) {
                if (typeof player.children[i].exits === "function")
                    menu = player.children[i]
            }
            verify(menu !== null && menu.visible)
            mpvController.playbackEnded(0, 0, "failed")
            verify(!menu.visible)
            verify(noticeOf(player).visible)
            keyClick(Qt.Key_Return)
            compare(mpvController.loads, 2)
            verify(!menu.visible)
            verify(!noticeOf(player).visible)
            verify(tapeOf(player).visible)
        }

        // A video chosen while yt-dlp, too old for YouTube, is updated: the
        // loading screen says so, mpv is started once the update is over, at
        // the point asked for, and back meanwhile leaves the player, none of
        // its keys reaching mpv.
        function test_youtubeWaitsForYtDlpsUpdate() {
            var talk = { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123", title: "A Talk" } }
            appCore.settings = { resume_playback: "Always" }
            youtubeBackend.saved = { pos: 90000 }
            youtubeBackend.updating = true
            var player = open("youtube", "Player.qml", talk)
            compare(mpvController.loads, 0)
            var tape = tapeOf(player)
            verify(tape.visible)
            verify(tape.title.indexOf("Updating yt-dlp") === 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.keys, [])

            player = open("youtube", "Player.qml", talk)
            compare(mpvController.loads, 0)
            youtubeBackend.updating = false
            compare(mpvController.loads, 1)
            compare(player.lastStartMs, 90000)
            compare(tapeOf(player).title, "")
            keyClick(Qt.Key_Escape)
            compare(mpvController.keys, ["ESC"])
            compare(root.backs, 1)
        }

        // YouTube's player hands mpv the subtitle language of Subtitles In
        // while Subtitles is on, none on Subtitles In's Any (saved "-", and
        // where nothing is saved), and none with Subtitles off.
        function test_youtubeSubtitleLanguages_data() {
            return [{ tag: "a language", settings: { subtitles: "On", subtitle_language: "tr" }, track: 0, langs: ["tr"] },
                    { tag: "Any", settings: { subtitles: "On", subtitle_language: "-" }, track: 0, langs: [] },
                    { tag: "nothing saved", settings: { subtitles: "On" }, track: 0, langs: [] },
                    { tag: "with automatic captions, Any", settings: { subtitles: "With Auto", subtitle_language: "-" },
                      track: 0, langs: [] },
                    { tag: "off", settings: { subtitles: "Off", subtitle_language: "tr" }, track: -2, langs: [] }]
        }
        function test_youtubeSubtitleLanguages(data) {
            appCore.settings = data.settings
            open("youtube", "Player.qml", { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123",
                                                    title: "A Talk" } })
            compare(mpvController.loads, 1)
            compare(mpvController.subTracks, [data.track])
            compare(mpvController.subLangs, [data.langs])
        }

        // The NFC Reader's player starts a card's video with Auto Show
        // Subtitles as its backend reads the setting: one saved in its old
        // On/Off form (true or false) plays subtitles On or Forced Only,
        // not Off.
        function test_nfcReaderSubtitlesAsSaved_data() {
            return [{ tag: "old On", saved: true, subTrack: 0 },
                    { tag: "old Off", saved: false, subTrack: -1 },
                    { tag: "On", saved: "on", subTrack: 0 },
                    { tag: "Forced Only", saved: "forced", subTrack: -1 },
                    { tag: "Off", saved: "off", subTrack: -2 },
                    { tag: "nothing saved", saved: undefined, subTrack: -1 }]
        }
        function test_nfcReaderSubtitlesAsSaved(data) {
            appCore.settings = { auto_subtitles: data.saved }
            open("nfc_reader", "Player.qml", { videoPath: "/films/A.mkv", title: "A" })
            compare(mpvController.loads, 1)
            compare(mpvController.subTracks, [data.subTrack])
        }

        // Ambient:Mode's picker: select starts from any row, VIDEO's (where
        // the cursor is as it opens) as START's, ◄ ► still changing the
        // row's value; the hint bar says START, CHANGE only where a row has
        // more than one value. With nothing to play, back alone, and select
        // starts nothing.
        function test_ambientPicker_data() {
            return [{ tag: "keyboard", hints: root.keyboardHints },
                    { tag: "pad", hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) }]
        }
        function test_ambientPicker(data) {
            root.hints = data.hints
            var h = data.hints
            var footer = function(view) {
                for (var i = 0; i < view.children.length; i++) {
                    var item = view.children[i]
                    if (typeof item.text === "string" && item.text.indexOf(":BACK") >= 0)
                        return item.text
                }
                return ""
            }
            var view = open("ambient_mode", "Items.qml", {})
            compare(footer(view), h.back + ":BACK")
            // Its folder named, as it is written.
            compare(findChild(view, "emptyFolder").text, "/media/Ambient Mode")
            verify(findChild(view, "emptyFolder").visible)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 0)

            ambientModeBackend.videos = [{ name: "Fireplace", path: "/ambient/Fireplace.mp4" },
                                         { name: "Rain", path: "/ambient/Rain.mp4" }]
            view = open("ambient_mode", "Items.qml", {})
            compare(view.focusRow, 0)
            compare(footer(view), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.change + ":CHANGE "
                                  + h.select + ":START")
            keyClick(Qt.Key_Right)
            compare(view.videoIndex, 1)
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Player.qml")
            compare(root.navigations[0].params.videoPath, "/ambient/Rain.mp4")
            // AUDIO: the video's own alone, nothing to change.
            keyClick(Qt.Key_Down)
            compare(footer(view), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.select + ":START")
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 2)
            keyClick(Qt.Key_Down)
            compare(footer(view), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.select + ":START")
            keyClick(Qt.Key_Return)
            compare(root.navigations.length, 3)
            root.hints = root.keyboardHints
        }

        // A row with one choice shows that choice, without ◄ ►: one video
        // and no music, VIDEO shows the video's name and AUDIO VIDEO AUDIO,
        // each line as tall as its row; a second video brings the arrows.
        function test_ambientPickerOneChoiceShown_data() {
            return [{ tag: "one video", videos: 1, arrows: false },
                    { tag: "two videos", videos: 2, arrows: true }]
        }
        function test_ambientPickerOneChoiceShown(data) {
            ambientModeBackend.videos = [{ name: "Fireplace", path: "/ambient/Fireplace.mp4" },
                                         { name: "Rain", path: "/ambient/Rain.mp4" }].slice(0, data.videos)
            ambientModeBackend.audios = []
            var view = open("ambient_mode", "Items.qml", {})
            var line = function(item, text) {
                if (item.textItem !== undefined && item.text === text)
                    return item
                for (var i = 0; i < item.children.length; i++) {
                    var found = line(item.children[i], text)
                    if (found)
                        return found
                }
                return null
            }
            var arrows = function(item) {
                var n = item.text === "►" && item.visible ? 1 : 0
                for (var i = 0; i < item.children.length; i++)
                    n += arrows(item.children[i])
                return n
            }
            for (var name of ["Fireplace", "VIDEO AUDIO"]) {
                var value = line(view, name)
                verify(value !== null, name)
                verify(value.visible, name)
                compare(value.height, root.menuRowHeight, name)
                verify(value.textItem.height > 0 && value.textItem.y >= 0
                       && value.textItem.y + value.textItem.height <= value.height, name)
            }
            compare(arrows(view), data.arrows ? 1 : 0)
        }

        // An empty media folder says so, naming the setting that picks it as
        // the module's settings page does: Media Folder.
        function test_emptyMediaFolderNamesItsSetting_data() {
            return [{ tag: "local_files", module: "local_files", says: "Add files to the Local Files media folder" },
                    { tag: "ambient_mode", module: "ambient_mode", says: "Add videos to the Ambient:Mode media folder" }]
        }
        function test_emptyMediaFolderNamesItsSetting(data) {
            localFilesBackend.folder = []
            ambientModeBackend.videos = []
            var texts = function(item) {
                var found = typeof item.text === "string" && item.visible ? [item.text] : []
                for (var i = 0; i < item.children.length; i++)
                    found = found.concat(texts(item.children[i]))
                return found
            }
            var view = open(data.module, "Items.qml", {})
            tryVerify(function() { return texts(view).indexOf(data.says) >= 0 }, 2000, texts(view).join(" | "))
            compare(texts(view).filter(function(t) { return /directory/i.test(t) }), [])
        }

        // The Scripts module's list: ► puts a script on the main menu (or
        // takes it off), which the hint bar and the help line say in those
        // words; an empty folder has back alone.
        function test_scriptsHints_data() {
            return [{ tag: "keyboard", hints: root.keyboardHints },
                    { tag: "pad", hints: Object.assign({}, root.keyboardHints, { back: "[B]", select: "[A]" }) }]
        }
        function test_scriptsHints(data) {
            root.hints = data.hints
            var h = data.hints
            var footer = function(view) {
                for (var i = 0; i < view.children.length; i++) {
                    var item = view.children[i]
                    if (typeof item.text === "string" && item.text.indexOf(":BACK") >= 0)
                        return item.text
                }
                return ""
            }
            var items = open("scripts", "Items.qml", {})
            compare(footer(items), h.back + ":BACK " + h.navigate + ":NAVIGATE " + h.browse + ":ON MAIN MENU "
                                   + h.select + ":RUN")
            loader.source = ""
            scriptsBackend.none = true
            items = open("scripts", "Items.qml", {})
            compare(footer(items), h.back + ":BACK")
            compare(findChild(items, "emptyFolder").text, "/home/pi/Scripts")
            verify(findChild(items, "emptyFolder").visible)
            root.hints = root.keyboardHints
        }

        // A script run at start ends on its last view, with nothing behind it.
        // Back leaves the module; on a locked cabinet, which it can't leave,
        // it goes to the scripts' list, where it then stays. Run again from
        // the list, back is the list as ever.
        function test_scriptsRunAtStart_data() {
            return [{ tag: "console", script: "backup.sh", view: "Console.qml", locked: true },
                    { tag: "takeover", script: "game.sh", view: "Takeover.qml", locked: true },
                    { tag: "not locked", script: "backup.sh", view: "Console.qml", locked: false }]
        }
        function test_scriptsRunAtStart(data) {
            root.leavingBarred = data.locked
            appCore.settings = { startup_script: data.script }
            var backs = 0
            var left = function() { backs++ }
            var router = open("scripts", "Root.qml", { fromAppStartup: true })
            router.goBack.connect(left)
            var shown = function() {
                var inner = null
                for (var i = 0; i < router.children.length; i++) {
                    if (router.children[i].source !== undefined && router.children[i].item)
                        inner = router.children[i]
                }
                return inner ? String(inner.source).split("/").pop() : ""
            }
            tryCompare(scriptsBackend, "runs", [data.script], 3000)
            compare(shown(), data.view)
            scriptsBackend.finish(11, "failed", "KILLED BY SIGNAL 11")
            compare(shown(), data.view)
            verify(hasText(router, "KILLED BY SIGNAL 11"))
            keyClick(Qt.Key_Escape)
            if (!data.locked) {
                compare(backs, 1)
                return
            }
            tryVerify(function() { return shown() === "Items.qml" })
            compare(backs, 0)
            compare(scriptsBackend.runs.length, 1)
            keyClick(Qt.Key_Escape)
            compare(shown(), "Items.qml")
            compare(backs, 1)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return shown() === "Console.qml" })
            compare(scriptsBackend.runs, [data.script, "hello.sh"])
            scriptsBackend.finish(0, "ok", "EXIT 0")
            keyClick(Qt.Key_Escape)
            tryVerify(function() { return shown() === "Items.qml" })
            compare(backs, 1)
        }
        function hasText(item, text) {
            if (item.text === text)
                return true
            for (var i = 0; i < item.children.length; i++) {
                if (hasText(item.children[i], text))
                    return true
            }
            return false
        }

        // ► that couldn't be saved says so; OK gives the list the keys back.
        function test_scriptsFavoriteNotSaved() {
            var items = open("scripts", "Items.qml", {})
            var asks = scriptsBackend.favoriteAsks
            var notice = findChild(items, "favoriteFailed")
            verify(!notice.visible)
            keyClick(Qt.Key_Right)
            compare(scriptsBackend.favoriteAsks, asks + 1)
            verify(notice.visible)
            compare(notice.promptKind, "notice")
            keyClick(Qt.Key_Return)
            verify(!notice.visible)
            keyClick(Qt.Key_Down)
            compare(items.currentScript.name, "Hello")
        }

        // The Scripts module's Run script? asks as the players do: Cancel
        // under the cursor, ▲ ▼ round both ends, Run starting the script;
        // Cancel and back leave the list with the keys. Asked for a main
        // menu favourite, they go back to the menu instead.
        function test_scriptsRunQuestion() {
            var items = open("scripts", "Items.qml", {})
            compare(items.currentScript.name, "Backup")
            keyClick(Qt.Key_Return)
            var prompt = promptOf(items)
            verify(prompt.visible)
            compare(prompt.promptText, "Run script?")
            compare(prompt.subtitleText, "Backup")
            compare(prompt.choices.map(function(c) { return c.label }), ["Cancel", "Run"])
            compare(prompt.choiceIndex, 0)
            keyClick(Qt.Key_Up)
            compare(prompt.choiceIndex, 1)
            keyClick(Qt.Key_Down)
            compare(prompt.choiceIndex, 0)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Down)
            compare(prompt.choiceIndex, 0)
            keyClick(Qt.Key_Return)                 // Cancel
            verify(!prompt.visible)
            keyClick(Qt.Key_Down)                   // the list's keys again
            compare(items.currentScript.name, "Hello")
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Return)
            verify(prompt.visible)
            keyClick(Qt.Key_Escape)
            verify(!prompt.visible)
            compare(root.backs, 0)
            compare(root.navigations.length, 0)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Up)                     // round to Run
            keyClick(Qt.Key_Return)
            verify(!prompt.visible)
            compare(root.navigations.length, 1)
            compare(root.navigations[0].path, "Console.qml")
            compare(root.navigations[0].params.basename, "backup.sh")

            for (var key of [Qt.Key_Escape, Qt.Key_Return]) {
                items = open("scripts", "Items.qml", { confirmScript: "backup.sh" })
                prompt = promptOf(items)
                tryVerify(function() { return prompt.visible })
                var backs = root.backs
                keyClick(key)
                compare(root.backs, backs + 1)
            }
            compare(root.navigations.length, 1)
        }

        // mpv missing, for a playlist: said so, not its videos blamed, with
        // RETRY.
        function test_playlistsPlayerSaysMpvIsMissing() {
            var player = open("playlists", "Player.qml", { playlistId: "p1", name: "Night", startMs: 0, plPos: 0 })
            compare(mpvController.loads, 1)
            mpvController.playerFailed = true
            mpvController.lastError = "mpv is not installed"
            mpvController.lastErrorDetail = "On macOS: brew install mpv"
            mpvController.playbackEnded(0, 0, "failed")
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.title, "Playback failed")
            compare(notice.reason, "mpv is not installed")
            compare(notice.detail, "On macOS: brew install mpv")
            keyClick(Qt.Key_Return)
            compare(mpvController.loads, 2)
        }

        // A still picture never moves mpv's clock: with one in what plays,
        // the loading screen stands until mpv shows its first picture, and a
        // playlist none of whose videos would play says so.
        function test_stillPicturesLoadToo_data() {
            return [{ tag: "playlists", params: { playlistId: "p1" } },
                    { tag: "local_files", params: { filePath: "/films/cover.jpg", title: "cover.jpg" } }]
        }
        function test_stillPicturesLoadToo(data) {
            playlistsBackend.images = true
            var player = open(data.tag, "Player.qml", data.params)
            compare(mpvController.loads, 1)
            verify(tapeOf(player).visible)
            mpvController.playbackEnded(0, 0, "failed")
            verify(noticeOf(player).visible)
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            compare(mpvController.loads, 2)
            verify(tapeOf(player).visible)
            mpvController.pictureShown()
            verify(!tapeOf(player).visible)
            mpvController.playbackEnded(0, 0, "eof")
            compare(root.backs, 1)
        }
        // A film's stands until its first position, as before.
        function test_aFilmLoadsUntilItsFirstPosition() {
            var player = open("local_files", "Player.qml", { filePath: "/films/A.mkv", title: "A.mkv" })
            mpvController.pictureShown()
            verify(!player.playbackStarted)
            verify(tapeOf(player).visible)
        }

        // PLAY FROM HERE on a video that can't play yet (not downloaded, its
        // download failed, its file or server gone) says why, and plays
        // nothing, not the list from its first video; on one that can, the
        // list plays from it.
        function test_playlistsPlayFromHereOnAVideoThatCannotPlay_data() {
            return [{ tag: "queued", item: { id: "v2", state: "queued" }, why: "It is not on the device yet" },
                    { tag: "downloading", item: { id: "v2", state: "downloading" }, why: "It is not on the device yet" },
                    { tag: "failed", item: { id: "v2", state: "failed", reason: "Private video." },
                      why: "Its download failed", detail: "Private video." },
                    { tag: "refused", item: { id: "v2", state: "failed", reason: "not allowed" },
                      why: "Its download failed", detail: "The server doesn't let this user download it" },
                    { tag: "file gone", item: { id: "v2", state: "missing" }, why: "Its file is not there" },
                    { tag: "file gone since", item: { id: "v2", state: "ready" }, found: { v2: "missing" },
                      why: "Its file is not there" },
                    { tag: "signed out", item: { id: "v2", state: "missing", reason: "signed out" },
                      why: "Its server is signed out" }]
        }
        function test_playlistsPlayFromHereOnAVideoThatCannotPlay(data) {
            playlistsBackend.kind = "offline"
            playlistsBackend.items = [{ id: "v1", state: "ready" }, data.item]
            playlistsBackend.unplayable = ["v2"]
            playlistsBackend.foundStates = data.found || {}
            var player = open("playlists", "Player.qml", { playlistId: "p1", fromItemId: "v2" })
            compare(mpvController.loads, 0)
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.title, "Could not play")
            compare(notice.reason, data.why)
            compare(notice.detail, data.detail || "")
            keyClick(Qt.Key_Return)
            compare(root.backs, 1)
            compare(mpvController.loads, 0)

            open("playlists", "Player.qml", { playlistId: "p1", fromItemId: "v1" })
            compare(mpvController.loads, 1)
            compare(mpvController.playlistStarts, [0])
        }

        // An offline list with nothing on the device yet says so, and what
        // the first of its downloads that failed said.
        function test_playlistsNothingOnTheDevice() {
            playlistsBackend.kind = "offline"
            playlistsBackend.items = [{ id: "v1", title: "A", state: "queued" },
                                      { id: "v2", title: "B", state: "failed",
                                        reason: "not enough free space: less than 200 MB would be left" }]
            playlistsBackend.unplayable = ["v1", "v2"]
            var player = open("playlists", "Player.qml", { playlistId: "p1" })
            compare(mpvController.loads, 0)
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.title, "Nothing to play")
            compare(notice.reason, "None of its videos is on the device yet")
            compare(notice.detail, "B: not enough free space: less than 200 MB would be left")
        }

        // The players that go back without a word when their video fails
        // (YouTube's, the NFC Reader's and Playlists' once the first picture
        // has shown)
        // have MpvController say so in the log (logFailure), once: which
        // player and what it played, why left to MpvController's own last
        // error. Before the first picture the three with a notice show it,
        // and nothing is logged. A card's stream goes as its address, which
        // logFailure cuts down to its host (playback_retire).
        function test_failedPlaybackIsLogged_data() {
            var stream = "https://nas.example:8096/Videos/7/stream?static=true&api_key=made-up-key"
            return [{ tag: "youtube", module: "youtube", notice: true,
                      params: { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123",
                                        title: "A Talk", path: "abc123", name: "A Talk" } },
                      said: ["YouTube Player", "\"A Talk\" (abc123)", ""] },
                    { tag: "nfc_reader", module: "nfc_reader", notice: true,
                      params: { videoPath: "/films/Night Film.mkv", title: "Night Film" },
                      said: ["NfcReader Player", "\"Night Film\"", ""] },
                    { tag: "nfc_reader, a stream", module: "nfc_reader", notice: true,
                      params: { videoPath: stream, title: "" },
                      said: ["NfcReader Player", stream, ""] },
                    { tag: "playlists", module: "playlists", notice: true, plPos: 1,
                      params: { playlistId: "p1" },
                      said: ["Playlists Player", "\"Night\", video 2", ""] }]
        }
        function test_failedPlaybackIsLogged(data) {
            var player = open(data.module, "Player.qml", data.params)
            compare(mpvController.loads, 1)
            mpvController.lastError = "mpv could not play it"
            if (data.notice) {
                // Before the first picture: the notice, and nothing in the log.
                mpvController.playbackEnded(0, 0, "failed")
                verify(noticeOf(player).visible)
                compare(root.backs, 0)
                compare(mpvController.failures, [])
                keyClick(Qt.Key_Return)  // RETRY
                compare(mpvController.loads, 2)
                player.playbackStarted = true
                if (data.plPos !== undefined)
                    player.lastKnownPlaylistPos = data.plPos
            }
            mpvController.playbackEnded(60000, 600000, "failed")
            compare(mpvController.failures, [data.said])
            compare(root.backs, 1)
            if (data.notice)
                verify(!noticeOf(player).visible)
        }

        // A video that ends any other way is not logged as failed.
        function test_endedPlaybackIsNotLoggedAsFailed() {
            for (var module of ["youtube", "nfc_reader", "playlists", "ambient_mode"]) {
                var params = module === "youtube" ? { item: { url: "https://www.youtube.com/watch?v=abc123", videoId: "abc123" } }
                           : module === "playlists" ? { playlistId: "p1" } : { videoPath: "/films/A.mkv" }
                var player = open(module, "Player.qml", params)
                if (module !== "ambient_mode")
                    player.playbackStarted = true
                var backs = root.backs
                mpvController.playbackEnded(60000, 600000, "stopped")
                compare(root.backs, backs + 1)
                loader.source = ""
            }
            compare(mpvController.failures, [])
        }

        // Ambient Mode: a clip mpv can't play says why (PlaybackNotice), at
        // any time, its own audio stopped with it and nothing in the log;
        // RETRY starts the clip and its audio again, and back from a second
        // failure leaves. A clip or a shuffle alike.
        function test_ambientPlayerSaysWhy_data() {
            return [{ tag: "a clip", params: { videoPath: "/ambient/Fireplace.mp4", audioPath: "/ambient/Rain.mp3" } },
                    { tag: "shuffled", params: { videoPaths: ["/ambient/A.mp4", "/ambient/B.mp4"],
                                                 audioPaths: ["/ambient/Rain.mp3", "/ambient/Wind.mp3"] } }]
        }
        function test_ambientPlayerSaysWhy(data) {
            var player = open("ambient_mode", "Player.qml", data.params)
            compare(mpvController.loads, 1)
            compare(ambientModeBackend.audioStarts, 1)
            mpvController.lastError = "mpv could not play it"
            mpvController.lastErrorDetail = "[ffmpeg] Fireplace.mp4: Invalid data found when processing input"
            mpvController.playbackEnded(60000, 600000, "failed")
            var notice = noticeOf(player)
            verify(notice !== null)
            verify(notice.visible)
            compare(notice.reason, "mpv could not play it")
            compare(notice.detail, "[ffmpeg] Fireplace.mp4: Invalid data found when processing input")
            verify(notice.canRetry)
            compare(ambientModeBackend.audioStops, 1)
            compare(mpvController.failures, [])
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)  // RETRY
            verify(!notice.visible)
            compare(mpvController.loads, 2)
            compare(ambientModeBackend.audioStarts, 2)
            mpvController.playbackEnded(0, 0, "failed")
            verify(notice.visible)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(mpvController.loads, 2)
            compare(ambientModeBackend.audioStops, 2)
        }

        // Plex's live channels: one that can't be tuned says why in the
        // server's words (PlaybackNotice), its tuner let go of; RETRY tunes
        // it again. One mpv can't play, or whose stream breaks off, says
        // mpv's words the same way, and back leaves for the channel list.
        // An error elsewhere while it plays ends nothing. The notice says
        // it: nothing goes to the log.
        function test_plexLiveChannelFailureSaysWhy() {
            var channel = { channelId: "c5", number: "5", title: "News" }
            var player = open("plex", "LivePlayer.qml", { channel: channel })
            compare(plexBackend.tunes, 1)
            plexBackend.errorOccurred("TUNE FAILED: no playable stream")
            var notice = noticeOf(player)
            verify(notice.visible)
            compare(notice.reason, "The channel could not be tuned")
            compare(notice.detail, "TUNE FAILED: no playable stream")
            compare(plexBackend.cancels, 1)
            compare(plexBackend.liveStops, 1)
            compare(root.backs, 0)
            compare(mpvController.loads, 0)
            keyClick(Qt.Key_Return)  // RETRY
            verify(!notice.visible)
            compare(plexBackend.tunes, 2)
            plexBackend.streamUrlReady("http://plex/live/c5.m3u8", "token")
            compare(mpvController.loads, 1)
            player.playbackStarted = true
            plexBackend.errorOccurred("LOAD HUBS FAILED: timeout")
            verify(!notice.visible)
            compare(plexBackend.liveStops, 1)
            mpvController.lastError = "mpv could not play it"
            mpvController.playbackEnded(0, 0, "failed")
            verify(notice.visible)
            compare(notice.reason, "mpv could not play it")
            compare(plexBackend.liveStops, 2)
            compare(root.backs, 0)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
            compare(plexBackend.tunes, 2)
            compare(plexBackend.liveStops, 2)
            compare(mpvController.failures, [])
        }

        // Plex's Extras: the stream an extra's PLAY asked for won't come.
        // The list has the keys again, and the log the extra and the
        // server's words; an error with nothing launching is no failure of
        // an extra's.
        function test_plexExtraThatWontStreamIsLogged() {
            var extras = open("plex", "Extras.qml", { ratingKey: "10", itemTitle: "FILM",
                                                      extras: [{ ratingKey: "9", partKey: "/library/parts/9",
                                                                 title: "Trailer", extraTypeLabel: "TRAILER",
                                                                 forceTranscode: true }] })
            plexBackend.errorOccurred("LOAD HUBS FAILED: timeout")
            compare(mpvController.failures, [])
            keyClick(Qt.Key_Return)
            compare(plexBackend.transcodes, 1)
            verify(extras.launchingExtra !== null)
            plexBackend.errorOccurred("TRANSCODE FAILED: Forbidden")
            compare(mpvController.failures, [["Extras", "\"Trailer\" (9)", "TRANSCODE FAILED: Forbidden"]])
            verify(extras.launchingExtra === null)
            compare(root.backs, 0)
            compare(root.navigations.length, 0)
            keyClick(Qt.Key_Return)
            compare(plexBackend.transcodes, 2)
        }

        // A playlist's page (modules/playlists/views/Playlist.qml): its list
        // (MenuList), the video under its cursor, the cursor taken to a
        // video, and select on that video with its nth choice (Play from
        // Here, Move Up, Move Down, Remove from Playlist).
        function menuOf(page) {
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].shownHeight !== undefined)
                    return page.children[i]
            }
            return null
        }
        function videoUnderCursor(page) {
            var row = page.currentRow
            return row && row.type === "item" ? row.item.id : ""
        }
        function cursorTo(page, itemId) {
            for (var n = 0; n <= page.rows.length; n++) {
                if (videoUnderCursor(page) === itemId)
                    return
                keyClick(Qt.Key_Down)
            }
            fail("no video " + itemId + " on the page")
        }
        function chooseForVideo(n) {
            keyClick(Qt.Key_Return)
            for (var i = 0; i < n; i++)
                keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
        }
        // Remove from Playlist, then Remove on its question.
        function removeVideo() {
            chooseForVideo(3)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
        }
        function videos(ids, failed) {
            return ids.split("").map(function(id) {
                return { id: id, key: "local:/films/" + id + ".mkv", title: "Film " + id.toUpperCase(),
                         module: "com.osdos.local_files", state: id === failed ? "failed" : "ready",
                         reason: id === failed ? "no answer" : "" }
            })
        }
        function videoOrder() {
            return playlistsBackend.items.map(function(item) { return item.id }).join("")
        }
        // The cursor's row is one of the rows the list shows whole.
        function cursorInView(menu) {
            var row = root.menuRowHeight
            var top = menu.currentIndex * row
            return top >= menu.contentY - 0.5 && top + row <= menu.contentY + menu.height + 0.5
        }

        // A video moved up or down takes the cursor with it, into view where
        // it left the rows shown; one that can't move leaves it where it is.
        // A video taken off leaves the cursor on the one that took its
        // place, the last one's on the new last.
        function test_playlistPageKeepsTheCursorOnItsVideo() {
            playlistsBackend.items = videos("abcdefghijkl", "")
            var page = open("playlists", "Playlist.qml", { playlistId: "p1" })
            var menu = menuOf(page)
            verify(menu !== null)

            // The last row in view, moved down: out of it, and shown again.
            cursorTo(page, "b")
            compare(menu.contentY, 0)
            verify(!cursorInView({ currentIndex: menu.currentIndex + 1, contentY: menu.contentY, height: menu.height }))
            chooseForVideo(2)
            compare(videoOrder(), "acbdefghijkl")
            compare(videoUnderCursor(page), "b")
            verify(cursorInView(menu))
            chooseForVideo(1)
            compare(videoOrder(), "abcdefghijkl")
            compare(videoUnderCursor(page), "b")
            verify(cursorInView(menu))

            // The first can't go up, the last can't go down.
            cursorTo(page, "a")
            chooseForVideo(1)
            compare(videoOrder(), "abcdefghijkl")
            compare(videoUnderCursor(page), "a")
            cursorTo(page, "l")
            chooseForVideo(2)
            compare(videoOrder(), "abcdefghijkl")
            compare(videoUnderCursor(page), "l")
            verify(cursorInView(menu))

            // Taken off: the next one in its place; the last: the new last.
            cursorTo(page, "c")
            removeVideo()
            compare(videoOrder(), "abdefghijkl")
            compare(videoUnderCursor(page), "d")
            cursorTo(page, "l")
            removeVideo()
            compare(videoOrder(), "abdefghijk")
            compare(videoUnderCursor(page), "k")
            verify(cursorInView(menu))
            // And the list not left scrolled past its new end.
            verify(menu.contentY <= page.rows.length * root.menuRowHeight - menu.height + 0.5)
        }

        // Plex's, Jellyfin's and Emby's main menu: back brings the cursor to
        // the row it left by the row's key, as CONTINUE WATCHING and NEXT UP
        // come or go at the top in the meantime, not to the row now in its
        // place. Every kind of row leaves its key.
        function test_librariesCursorBackOnItsRow_data() {
            return [{ tag: "plex", module: "plex" }, { tag: "jellyfin", module: "jellyfin" },
                    { tag: "emby", module: "emby" }]
        }
        function test_librariesCursorBackOnItsRow(data) {
            var backend = data.module === "plex" ? plexBackend : data.module === "emby" ? embyBackend : jellyfinBackend
            var library = function(key, title, type) {
                return { key: key, title: title, sectionId: key, sectionType: type, itemId: key, collectionType: type }
            }
            var films = library("1", "FILMS", "movies"), shows = library("2", "SHOWS", "tvshows")
            var watching = { key: "continue_watching", title: "CONTINUE WATCHING" }
            var nextUp = { key: "up_next", title: "NEXT UP" }
            var listOf = function(page) {
                for (var i = 0; i < page.children.length; i++) {
                    if (typeof page.children[i].positionViewAtIndex === "function")
                        return page.children[i]
                }
                return null
            }
            var page = open(data.module, "Libraries.qml", {})
            backend.librariesLoaded([films, shows])
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            var left = root.navigations[root.navigations.length - 1].listState
            compare(left.currentKey, "2")

            page = open(data.module, "Libraries.qml", { navListState: left })
            backend.librariesLoaded([watching, nextUp, films, shows])
            compare(listOf(page).currentIndex, 3)
            page = open(data.module, "Libraries.qml", { navListState: { currentIndex: 3, currentKey: "2" } })
            backend.librariesLoaded([films, shows])
            compare(listOf(page).currentIndex, 1)
            // The row left gone: its place.
            page = open(data.module, "Libraries.qml", { navListState: { currentIndex: 0, currentKey: "continue_watching" } })
            backend.librariesLoaded([films, shows])
            compare(listOf(page).currentIndex, 0)

            if (data.module === "plex")
                return
            var rows = [watching, nextUp, films, shows, library("3", "SETS", "boxsets"),
                        library("4", "HOME", "homevideos")]
            page = open(data.module, "Libraries.qml", {})
            backend.librariesLoaded(rows)
            for (var i = 0; i < rows.length; i++) {
                keyClick(Qt.Key_Return)
                compare(root.navigations[root.navigations.length - 1].listState.currentKey, rows[i].key)
                keyClick(Qt.Key_Down)
            }
        }

        // Plex's show page: PLAY's Play Next Episode asks for the show's On
        // Deck, the button reading WAIT… and select left off the hints
        // meanwhile. With nothing on deck, the first season with episodes
        // not watched, the numbered ones before Specials. A failure says
        // so, as the server put it.
        function test_plexShowPlayNextEpisode() {
            plexBackend.childrenAsks = []
            plexBackend.onDeckAsks = 0
            var page = open("plex", "ItemShow.qml", { item: { ratingKey: "show", title: "Show" } })
            compare(plexBackend.childrenAsks, ["show"])
            plexBackend.childrenLoaded(rowLists.of([
                { ratingKey: "s0", title: "Specials", index: 0, leafCount: 3, viewedLeafCount: 0 },
                { ratingKey: "s1", title: "Season 1", index: 1, leafCount: 10, viewedLeafCount: 10 },
                { ratingKey: "s2", title: "Season 2", index: 2, leafCount: 10, viewedLeafCount: 2 }]))
            verify(!page.isLoading)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Return)
            compare(plexBackend.onDeckAsks, 1)
            verify(page.findingEpisode)
            var hints = null
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].objectName === "" && page.children[i].text !== undefined
                        && String(page.children[i].text).indexOf(":BACK") >= 0)
                    hints = page.children[i]
            }
            verify(hints !== null)
            verify(String(hints.text).indexOf("SELECT") < 0)
            plexBackend.inProgressEpisodeLoaded({})
            compare(plexBackend.childrenAsks, ["show", "s2"])
            verify(page.findingEpisode)
            var failed = findChild(page, "playFailed")
            plexBackend.errorOccurred("LOAD CHILDREN FAILED: no answer")
            verify(!page.findingEpisode)
            verify(failed.visible)
            compare(failed.promptText, "Can't play")
            compare(failed.subtitleText, "LOAD CHILDREN FAILED: no answer")
            keyClick(Qt.Key_Return)
            verify(!failed.visible)
            verify(String(hints.text).indexOf("SELECT") >= 0)

            // Every numbered season watched: Specials, which are not.
            plexBackend.childrenLoaded(rowLists.of([
                { ratingKey: "s0", title: "Specials", index: 0, leafCount: 3, viewedLeafCount: 0 },
                { ratingKey: "s1", title: "Season 1", index: 1, leafCount: 10, viewedLeafCount: 10 }]))
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Return)
            plexBackend.inProgressEpisodeLoaded({})
            compare(plexBackend.childrenAsks[plexBackend.childrenAsks.length - 1], "s0")
        }

        // Select Server with no server to choose says so, and lists those
        // found later, the cursor staying on its row; so does the main menu,
        // which offers the switch once there are two.
        function test_plexServerSelectListsServersFoundLater() {
            var page = open("plex", "ServerSelect.qml", { servers: [] })
            var listed = function() { return shownTexts(page).map(function(t) { return t.text }) }
            var none = function() { return listed().some(function(t) { return t.indexOf("NO SERVERS") === 0 }) }
            verify(none())
            var b = { machineId: "b", name: "Beta" }, c = { machineId: "c", name: "Gamma" }
            plexBackend.serversFound([b, c])
            verify(!none())
            verify(listed().indexOf("Beta") >= 0 && listed().indexOf("Gamma") >= 0)
            keyClick(Qt.Key_Down)
            plexBackend.serversFound([{ machineId: "a", name: "Alpha" }, b, c])
            keyClick(Qt.Key_Return)
            compare(plexBackend.serverSelects, ["c"])

            page = open("plex", "Libraries.qml", {})
            plexBackend.librariesLoaded([{ key: "1", title: "FILMS" }])
            verify(!page.canSwitchServer)
            plexBackend.switchable = [b, c]
            plexBackend.serversFound([b, c])
            verify(page.canSwitchServer)
        }

        // Plex's item and season pages say what didn't come: the item's
        // details, where it read LOADING... for good, or a season's episodes,
        // where PLAY did nothing. Select asks again, back leaves, and the
        // answer coming after all takes the notice off the page. An item with
        // nothing to play says so with nothing to ask again, and so does the
        // PLAY of a season without episodes, which stays.
        function test_plexPagesSayWhatDidNotCome() {
            var pages = [
                { view: "Item.qml", item: { ratingKey: "f1", type: "movie", title: "Film" }, title: "Can't load it",
                  asks: function() { return plexBackend.detailAsks },
                  answer: function() { plexBackend.itemLoaded({ ratingKey: "f1", title: "Film", audioStreams: [],
                                                                subtitleStreams: [] }) } },
                { view: "ItemSeason.qml", item: { ratingKey: "s1", title: "Season 1", index: 1 },
                  title: "Can't load the season", asks: function() { return plexBackend.childrenAsks },
                  answer: function() { plexBackend.childrenLoaded(rowLists.of([{ ratingKey: "e1", title: "Pilot", index: 1 }])) } }]
            for (var at of pages) {
                var key = at.item.ratingKey
                var page = open("plex", at.view, { item: at.item })
                var failed = findChild(page, "loadFailed")
                compare(at.asks(), [key])
                plexBackend.errorOccurred("LOAD FAILED: Connection refused")
                verify(failed.visible, at.view)
                compare(failed.title, at.title)
                compare(failed.detail, "LOAD FAILED: Connection refused")
                keyClick(Qt.Key_Return)
                verify(!failed.visible)
                compare(at.asks(), [key, key])
                plexBackend.errorOccurred("LOAD FAILED: Connection refused")
                verify(failed.visible)
                at.answer()
                verify(!failed.visible, at.view)
                verify(page.activeFocus)
                // Shown, the page takes no other request's error for its own.
                plexBackend.errorOccurred("LOAD HUBS FAILED: timeout")
                verify(!failed.visible)
                page = open("plex", at.view, { item: at.item })
                plexBackend.errorOccurred("LOAD FAILED: Connection refused")
                compare(root.backs, 0)
                keyClick(Qt.Key_Escape)
                compare(root.backs, 1)
                root.backs = 0
            }

            page = open("plex", "Item.qml", { item: pages[0].item })
            plexBackend.itemLoaded({})
            failed = findChild(page, "loadFailed")
            verify(failed.visible)
            compare(failed.reason, "The server has nothing of it to play")
            verify(!failed.canRetry)
            keyClick(Qt.Key_Return)
            compare(root.backs, 1)

            page = open("plex", "ItemSeason.qml", { item: pages[1].item })
            plexBackend.childrenLoaded(rowLists.of([]))
            keyClick(Qt.Key_Return)
            var played = findChild(page, "playFailed")
            verify(played.visible)
            compare(played.reason, "This season has no episodes")
            keyClick(Qt.Key_Return)
            verify(!played.visible)
            verify(page.activeFocus)
            compare(root.backs, 1)
        }

        // Jellyfin's and Emby's pages say what didn't come, where they read
        // LOADING... for good: an item's details, a show's seasons, a
        // season's episodes; select asks again, back leaves. A show's PLAY
        // that found nothing says so too, and stays on the show.
        function test_mediaServerPagesSayWhatDidNotCome_data() {
            return [{ tag: "jellyfin", module: "jellyfin" }, { tag: "emby", module: "emby" }]
        }
        function test_mediaServerPagesSayWhatDidNotCome(data) {
            var backend = data.module === "emby" ? embyBackend : jellyfinBackend
            var pages = [
                { view: "Item.qml", params: { item: { itemId: "f1", title: "Film" } },
                  title: "Can't load it", ask: ["detail", "f1"],
                  answer: function() { backend.itemLoaded({ itemId: "f1", title: "Film" }) } },
                { view: "ItemShow.qml", params: { item: { itemId: "sh1", title: "Show" } },
                  title: "Can't load the show", ask: ["seasons", "sh1"],
                  answer: function() { backend.seasonsLoaded([{ itemId: "se1", title: "Season 1", index: 1 }]) } },
                { view: "ItemSeason.qml", params: { item: { itemId: "se1", title: "Season 1" }, seriesId: "sh1" },
                  title: "Can't load the season", ask: ["episodes", "sh1", "se1"],
                  answer: function() { backend.episodesLoaded(rowLists.of([{ itemId: "e1", title: "Pilot", index: 1 }])) } }
            ]
            for (var i = 0; i < pages.length; i++) {
                backend.loads = []
                var page = open(data.module, pages[i].view, pages[i].params)
                compare(backend.loads, [pages[i].ask], pages[i].view)
                var failed = findChild(page, "loadFailed")
                verify(!failed.visible)
                backend.errorOccurred("LOAD FAILED: Connection refused")
                verify(failed.visible, pages[i].view)
                compare(failed.title, pages[i].title)
                compare(failed.detail, "LOAD FAILED: Connection refused")
                keyClick(Qt.Key_Return)
                verify(!failed.visible)
                compare(backend.loads, [pages[i].ask, pages[i].ask], pages[i].view)
                backend.errorOccurred("LOAD FAILED: Connection refused")
                verify(failed.visible)
                compare(root.backs, 0)
                keyClick(Qt.Key_Escape)
                compare(root.backs, 1, pages[i].view)
                root.backs = 0

                // The answer after an error that was another request's: the
                // page, with no notice over it.
                page = open(data.module, pages[i].view, pages[i].params)
                failed = findChild(page, "loadFailed")
                backend.errorOccurred("LOAD FAILED: Connection refused")
                verify(failed.visible)
                pages[i].answer()
                verify(!failed.visible, pages[i].view)
                verify(page.activeFocus)
            }

            // An answer that isn't the item (a proxy's sign-in page).
            page = open(data.module, "Item.qml", pages[0].params)
            backend.itemLoaded({ itemId: "" })
            verify(findChild(page, "loadFailed").visible)

            // A show's PLAY: the next episode that didn't come, and a show
            // with no episodes.
            page = open(data.module, "ItemShow.qml", { item: { itemId: "sh1", title: "Show" } })
            backend.seasonsLoaded([{ itemId: "se1", title: "Season 1", index: 1 }])
            var played = findChild(page, "playFailed")
            backend.loads = []
            keyClick(Qt.Key_Return)
            compare(backend.loads, [["nextUp", "sh1"]])
            backend.errorOccurred("LOAD SERIES NEXT UP FAILED: timeout")
            verify(played.visible)
            compare(played.title, "Can't play")
            verify(!findChild(page, "loadFailed").visible)
            keyClick(Qt.Key_Return)
            verify(!played.visible)
            compare(root.backs, 0)
            keyClick(Qt.Key_Return)
            backend.seriesNextUpReady({})
            compare(backend.loads[backend.loads.length - 1], ["episodes", "sh1", "se1"])
            backend.episodesLoaded(rowLists.of([]))
            verify(played.visible)
            compare(played.reason, "This show has no episodes")
            keyClick(Qt.Key_Escape)
            verify(!played.visible)
            compare(root.backs, 0)
        }

        // Add Videos: what became of a video selected shows on its help
        // line with Settings' Help Line off too, the only sign of it.
        function test_addVideosSaysWhatBecameOfAVideo() {
            var page = open("playlists", "AddVideos.qml", { playlistId: "p1", playlistName: "Night" })
            var help = null
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].frameRole === "help")
                    help = page.children[i]
            }
            verify(help !== null)
            root.helpLine = false
            try {
                verify(!help.shown)
                page.add({ module: "com.osdos.local_files", entry: { title: "Film A" } })
                compare(page.outcome, "Added: Film A")
                verify(help.shown)
                compare(help.text, "Added: Film A")
            } finally {
                root.helpLine = true
            }
        }

        // Add Videos: a folder its source couldn't list says why on the help
        // line, as the source's own module does: YouTube's in yt-dlp's words
        // (YouTubeBackend.problem) in any of its folders, a server's in the
        // one it gave no answer for, by the server's kind. What became of a
        // video selected goes before it, and elsewhere the line is as ever.
        function test_addVideosSaysWhyASourceFailed() {
            appCore.modulesOn = ["com.osdos.youtube", "com.osdos.jellyfin"]
            youtubeBackend.folders = { home: [{ name: "Playlists", path: "playlists", isFolder: true }],
                                       playlists: null }
            var page = open("playlists", "AddVideos.qml", { playlistId: "p1", playlistName: "Night" })
            var help = null
            for (var i = 0; i < page.children.length; i++) {
                if (page.children[i].frameRole === "help")
                    help = page.children[i]
            }
            compare(help.text, "Choose the videos to add")
            // YouTube, then its playlists, which don't come.
            keyClick(Qt.Key_Return)
            compare(help.text, "Choose the videos to add")
            keyClick(Qt.Key_Return)
            compare(help.text, "Choose the videos to add")
            youtubeBackend.folders = { home: youtubeBackend.folders.home, playlists: [] }
            youtubeBackend.problem = "Could not load the playlists: The playlist does not exist"
            youtubeBackend.listingReady("playlists")
            compare(help.text, youtubeBackend.problem)
            page.outcome = "Added: Film A"
            compare(help.text, "Added: Film A")
            page.outcome = ""
            keyClick(Qt.Key_Escape)
            keyClick(Qt.Key_Escape)
            compare(help.text, "Choose the videos to add")
            // Jellyfin, whose libraries don't come; its Continue Watching,
            // still on its way, says nothing of them.
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(help.text, "Choose the videos to add")
            playlistsBackend.failedListings = ["com.osdos.jellyfin|"]
            playlistsBackend.serverListingReady("com.osdos.jellyfin", "")
            compare(help.text, "Could not load this from Jellyfin: check its server, and the network")
            keyClick(Qt.Key_Return)
            compare(help.text, "Choose the videos to add")
        }

        // Remove from Playlist asks first, Cancel under the cursor: back
        // and Cancel keep the video, with the cursor on it. On an offline
        // list, Remove says the download goes too; a Local Files video has
        // none, and an online list's videos none either.
        function test_playlistPageAsksBeforeTakingAVideoOff() {
            playlistsBackend.kind = "offline"
            var list = videos("abc", "")
            list[1].module = "com.osdos.youtube"
            list[1].key = "youtube:b"
            playlistsBackend.items = list
            var page = open("playlists", "Playlist.qml", { playlistId: "p1" })
            var ask = findChild(page, "removeConfirm")
            cursorTo(page, "b")
            chooseForVideo(3)
            verify(ask.visible)
            compare(ask.subtitleText, "Film B")
            verify(ask.choices[1].description.indexOf("download") >= 0)
            keyClick(Qt.Key_Escape)
            verify(!ask.visible)
            compare(videoOrder(), "abc")
            compare(videoUnderCursor(page), "b")
            chooseForVideo(3)
            keyClick(Qt.Key_Return)
            compare(videoOrder(), "abc")
            compare(videoUnderCursor(page), "b")

            cursorTo(page, "c")
            chooseForVideo(3)
            compare(ask.choices[1].description, "")
            keyClick(Qt.Key_Escape)
            playlistsBackend.kind = "online"
            playlistsBackend.playlistsChanged()
            cursorTo(page, "b")
            chooseForVideo(3)
            compare(ask.choices[1].description, "")
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(videoOrder(), "ac")
        }

        // The lines above the videos come and go (Retry Downloads, with a
        // download that failed): the cursor keeps to its video as one fails,
        // and to the video that took the place of the failed one taken off.
        function test_playlistPageKeepsTheCursorAsItsLinesChange() {
            playlistsBackend.kind = "offline"
            playlistsBackend.items = videos("abcd", "")
            var page = open("playlists", "Playlist.qml", { playlistId: "p1" })
            cursorTo(page, "c")
            var rows = page.rows.length
            playlistsBackend.items = videos("abcd", "b")
            playlistsBackend.playlistsChanged()
            compare(page.rows.length, rows + 1)
            compare(videoUnderCursor(page), "c")

            cursorTo(page, "b")
            removeVideo()
            compare(page.rows.length, rows - 1)
            compare(videoOrder(), "acd")
            compare(videoUnderCursor(page), "c")

            // The only video taken off: a line of the menu, none left to be on.
            playlistsBackend.items = videos("a", "")
            playlistsBackend.playlistsChanged()
            cursorTo(page, "a")
            removeVideo()
            compare(videoOrder(), "")
            verify(page.currentRow !== undefined)
            compare(page.currentRow.type, "delete")
        }

        // Plex's libraries in a monitor layout's frame (Settings → Look →
        // Menu Layout): the list where the frame has its rows, as tall as
        // the pane with no help line under it, each row drawn the layout's
        // way, and the frame's title the way to it.
        function test_librariesInAMonitorLayout_data() {
            return [{ tag: "Studio Monitor", layout: "Studio Monitor" }, { tag: "Broadcast", layout: "Broadcast" },
                    { tag: "Flat Panel", layout: "Flat Panel" }]
        }
        function test_librariesInAMonitorLayout(data) {
            root.menuLayout = data.layout
            var page = open("plex", "Libraries.qml", {})
            var made = []
            for (var i = 0; i < 14; i++)
                made.push({ key: "lib" + i, title: "Library " + (i + 1), type: "movie" })
            plexBackend.librariesLoaded(made)
            var list = null
            for (var c = 0; c < page.children.length && !list; c++) {
                if (page.children[c].currentIndex !== undefined && page.children[c].count === 14)
                    list = page.children[c]
            }
            verify(list !== null)
            compare(list.x, root.chrome.listX)
            compare(list.y, root.chrome.listY)
            compare(list.width, root.chrome.listWidth)
            compare(list.height, root.chrome.tallHeight)
            var drawn = null
            var seek = function(item) {
                for (var i = 0; i < item.children.length && !drawn; i++) {
                    var child = item.children[i]
                    if (child.pal !== undefined && child.label === "Library 1")
                        drawn = child
                    else
                        seek(child)
                }
            }
            seek(list)
            verify(drawn !== null && drawn.selected, "the row as the layout draws one")
            verify(root.chrome.title.indexOf("Server") >= 0, root.chrome.title)
            if (data.layout === "Flat Panel") {
                var per = Math.floor(list.height / root.chrome.rowHeight + 0.001)
                tryCompare(root.chrome, "pages", Math.ceil(14 / per))
                keyClick(Qt.Key_Up)
                compare(list.currentIndex, 13)
                compare(root.chrome.page, root.chrome.pages - 1)
            }
        }
    }
}
