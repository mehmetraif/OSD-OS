import QtQuick
import Components

FocusScope {
    id: playerRoot

    property var navParams: ({})

    signal goBack()
    // Emitted when autoplay advances in place, so Root can repoint the BACK
    // target to the now-playing episode's detail instead of the original one.
    signal updateBackItem(var item)

    property string streamUrl:    navParams.streamUrl    || ""
    property string plexToken:    navParams.plexToken    || ""
    property string ratingKey:    navParams.ratingKey    || ""
    property string partKey:      navParams.partKey      || ""
    property string partId:       navParams.partId       || ""
    property string sessionId:    navParams.sessionId    || ""
    property int    viewOffset:   navParams.viewOffset   || 0
    // The item's own resume point, which a stop before the first picture is
    // reported at: a queue and autoplay start their items at 0 whatever it is.
    property int    resumePoint:  navParams.resumePoint  || viewOffset
    // How long it is, from the server, and where the last start began: the
    // loading screen's counters.
    property int    itemDurationMs: navParams.duration   || 0
    property alias  lastStartMs:  session.startMs
    property string itemTitle:    navParams.title        || ""
    property var    audioStreams:     navParams.audioStreams     || []
    property var    subtitleStreams:  navParams.subtitleStreams  || []
    property int    audioIdx:    0
    property int    subtitleIdx: 0
    property bool   isTranscoding:    navParams.isTranscoding    || false
    property string selectedAudioId:    navParams.selectedAudioId    || ""
    property string selectedSubtitleId: navParams.selectedSubtitleId || "0"
    // Extras pass false: "next episode" has no meaning for a trailer/clip, so a
    // natural end must return to the Extras list instead of probing for one.
    property bool   allowAutoplay:      navParams.allowAutoplay !== false
    // False when this playback session must not write anything back to Plex.
    // Shuffle-mode NFC cards play as a jukebox: no timeline is reported, so the
    // show's watched state, Continue Watching and on-deck are all left alone.
    // Progress reporting is entirely client-side (the two update_timeline calls
    // below are the only ones), so suppressing them is sufficient — nothing
    // server-side marks an item watched. It also gates the per-part audio and
    // subtitle selections persisted on autoplay, which no card's playback
    // writes (see advanceToEpisode).
    property bool   trackProgress:      navParams.trackProgress !== false
    // Show/season ratingKey a shuffle card draws its episodes from; empty for
    // every other kind of playback, which advances sequentially.
    property string shuffleScope:       navParams.shuffleScope || ""
    // PLAY ALL / SHUFFLE over a playlist or collection: the ordered ratingKeys of
    // everything still to play, and where in them the current item sits. Empty for
    // every other kind of playback. A queue advances unconditionally — the user
    // asked for the whole set — so it is checked ahead of autoplayNext, and
    // QueuePlay.qml passes allowAutoplay: false to keep the two from racing.
    property var    queue:              navParams.queue || []
    property int    queueIndex:         navParams.queueIndex || 0

    property bool stoppedReported:    false
    property alias playbackStarted:   session.started
    property string resumeSetting:    "ask"
    property bool pendingRetryTranscode: false

    // Autoplay-next-episode. When enabled, a natural end-of-file advances to the
    // next episode in the same season, carrying over the audio/subtitle language.
    property bool   autoplayNext:       false
    property bool   pendingNextEpisode: false
    // The next video's details have come (advanceToEpisode): what it waits
    // for is its stream.
    property bool   nextFound:          false
    // The wait the server failed, for RETRY to go back to: "next" (the video
    // looked for), "stream" (its stream), "transcode" (the one a failed
    // direct play falls back to), "" for none.
    property string failedWait:         ""
    property string carryAudioLang:     ""        // language code of the chosen audio track
    property string carrySubLang:       "__off__" // language code, or "__off__" when subtitles are off

    // Waiting on the server with no mpv running: for the next episode, or for
    // the transcode a failed direct play falls back to.
    readonly property bool waiting: pendingNextEpisode || pendingRetryTranscode

    // A wait that won't end: the server failed it, or the user gave up on it
    // with back. Its answer, should it come, is dropped. A transcode a failed
    // direct play fell back to is reported stopped, as a failed one is, so
    // Plex doesn't keep the session playing; a next episode never started is
    // reported nothing, not even as the view goes (Component.onDestruction):
    // a stop at 0 would wipe its resume point.
    function endWait() {
        if (pendingRetryTranscode)
            reportStopped(lastKnownPositionMs, lastKnownDurationMs)
        stoppedReported = true
        pendingNextEpisode = false
        pendingRetryTranscode = false
        plexBackend.cancel_stream()
    }

    // Back to the detail screen from a wait that won't end.
    function leaveWaiting() {
        endWait()
        goBack()
    }

    // Where it is, as mpv says (PlayerSession).
    property alias lastKnownPositionMs: session.positionMs
    property alias lastKnownDurationMs: session.durationMs

    // A transcode of it asked for, the loading screen up while the server is
    // waited for: onStreamUrlReady starts it where it got to.
    function requestTranscode() {
        playbackStarted = false
        pendingRetryTranscode = true
        plexBackend.request_transcode(ratingKey, partKey, sessionId,
                                      selectedAudioId, selectedSubtitleId, 0)
    }

    // The video that failed, again where it got to (the notice's RETRY), as
    // it was played: direct, or the transcode a failed direct play fell back
    // to, a new one, its session over with the stop reported as it failed.
    // Reported as playing again from there. What the server failed is asked
    // for again: a queue stays on the item it was at.
    function retryPlayback() {
        var again = failedWait
        failedWait = ""
        if (again === "next") {
            askForNext()
            return
        }
        if (again === "stream") {
            pendingNextEpisode = true
            sessionId = plexBackend.new_session_id()
            plexBackend.start_stream({ ratingKey: ratingKey, partKey: partKey, forceTranscode: isTranscoding },
                                     sessionId, selectedAudioId, selectedSubtitleId)
            return
        }
        if (again === "transcode" || isTranscoding) {
            sessionId = plexBackend.new_session_id()
            requestTranscode()
            return
        }
        stoppedReported = false
        playbackStarted = false
        doStartPlayback(lastKnownPositionMs > 0 ? lastKnownPositionMs : lastStartMs)
    }

    focus: true

    Keys.onPressed: function(event) {
        // Under the resume question only its Ctrl chords come here: on to
        // Main.qml (Ctrl+Q), not to mpv.
        if (resumePrompt.visible)
            return
        if (waiting) {
            // No mpv to send the keys to: back leaves.
            if (root.isBack(event))
                leaveWaiting()
            event.accepted = true
        } else {
            session.forwardKey(event)
        }
    }
    Keys.onReleased: function(event) { session.releaseKey(event) }

    // First position update means mpv is up and playing: the loading
    // indicator goes (mpv's own window now covers the screen).
    PlayerSession {
        id: session
        player: playerRoot
    }

    // Report the final "stopped" timeline for the current episode exactly once.
    // The fallback position/duration are used only when no live value is known,
    // and the item's own resume point when neither is (a failure before the
    // first picture, back on the resume question): a stop at 0 would wipe it.
    function reportStopped(finalPositionMs, finalDurationMs) {
        if (stoppedReported) return
        stoppedReported = true
        if (!trackProgress) return
        var pos = lastKnownPositionMs || finalPositionMs || resumePoint
        var dur = lastKnownDurationMs || finalDurationMs
        plexBackend.update_timeline(ratingKey, partKey, "stopped", pos, dur)
    }

    function initStreamIndices() {
        var selAudio = navParams.selectedAudioId    || ""
        var selSub   = navParams.selectedSubtitleId || "0"
        for (var i = 0; i < audioStreams.length; i++) {
            if (audioStreams[i].id === selAudio) { audioIdx = i; break }
        }
        for (var j = 0; j < subtitleStreams.length; j++) {
            if (subtitleStreams[j].id === selSub) { subtitleIdx = j; break }
        }
        captureCarryLanguages()
    }

    // Record the language of the audio/subtitle selection this was opened with, so
    // the next episodes (which have different per-file stream IDs) can be matched by
    // language. Not of what an episode without that language plays with instead:
    // the one after it may have it again.
    function captureCarryLanguages() {
        var a = audioStreams[audioIdx]
        carryAudioLang = (a && a.language) ? a.language : ""
        // subtitleIdx 0 is the synthetic "OFF" entry — preserve "off" deliberately.
        var s = subtitleStreams[subtitleIdx]
        carrySubLang = (subtitleIdx === 0 || !s) ? "__off__" : (s.language || "")
    }

    // Select audioIdx/subtitleIdx on the current stream lists to match the carried
    // languages. Falls back to the first audio track / subtitles-off when no match.
    // Returns which of the two the episode has: { audio, subtitle }.
    function applyCarryLanguages() {
        var found = { audio: false, subtitle: carrySubLang === "__off__" }
        audioIdx = 0
        for (var i = 0; i < audioStreams.length; i++) {
            if (carryAudioLang && audioStreams[i].language === carryAudioLang) { audioIdx = i; found.audio = true; break }
        }
        subtitleIdx = 0
        if (carrySubLang !== "__off__" && carrySubLang !== "") {
            for (var j = 1; j < subtitleStreams.length; j++) {
                if (subtitleStreams[j].language === carrySubLang) { subtitleIdx = j; found.subtitle = true; break }
            }
        }
        return found
    }

    function buildSubArgs() {
        var allSubUrls = []
        for (var i = 1; i < subtitleStreams.length; i++) {
            if (subtitleStreams[i] && subtitleStreams[i].subUrl)
                allSubUrls.push(subtitleStreams[i].subUrl)
        }
        var selectedSub = subtitleIdx > 0 ? subtitleStreams[subtitleIdx] : null
        var selectedSubUrl = selectedSub ? (selectedSub.subUrl || "") : ""
        if (selectedSubUrl && allSubUrls.length > 1) {
            allSubUrls = allSubUrls.filter(function(u) { return u !== selectedSubUrl })
            allSubUrls.unshift(selectedSubUrl)
        }
        var subTrack
        if (subtitleIdx === 0)
            // OFF: none shown (--sid=no). The sidecars are loaded all the same,
            // for mpv's own subtitle cycle to reach.
            subTrack = -2
        else if (selectedSubUrl)
            subTrack = 0
        else {
            // A subtitle in the file itself (no key, so no sidecar). mpv numbers
            // the file's own subtitles first, 1 up, and the --sub-file sidecars
            // after them, so its --sid counts only the streams before it that
            // are in the file, not the sidecars Plex lists among them.
            subTrack = 0
            for (var k = 1; k <= subtitleIdx; k++) {
                if (!(subtitleStreams[k] && subtitleStreams[k].subUrl))
                    subTrack++
            }
        }
        return { urls: allSubUrls, track: subTrack }
    }

    // The stream into mpv from offsetMs: the loading screen shows while mpv
    // spins up (lastStartMs is its counter).
    function doStartPlayback(offsetMs) {
        lastStartMs = offsetMs
        if (isTranscoding) {
            // Transcode covers the full timeline (requested at offset 0), so seek mpv
            // to the resume point. This keeps everything before offsetMs seekable, so
            // the user can rewind past the resume point. Its subtitle, if any, is
            // burnt into the picture: no track for mpv to show (-2, --sid=no).
            mpvController.loadAndPlay({ url: streamUrl, startSeconds: offsetMs / 1000.0, subTrack: -2,
                                        plexToken: plexToken })
        } else {
            var sub = buildSubArgs()
            mpvController.loadAndPlay({ url: streamUrl, startSeconds: offsetMs / 1000.0,
                                        audioTrack: audioIdx + 1, subTrack: sub.track, subFiles: sub.urls,
                                        plexToken: plexToken })
        }
    }

    // The stream it waited for won't come: said so, with RETRY, and back from
    // it to the detail screen, not a black screen with no mpv to take a key.
    function waitFailed(msg, retry) {
        var next = pendingNextEpisode
        failedWait = !next ? "transcode" : nextFound ? "stream" : "next"
        endWait()
        failure.show(next ? "The next video could not be started" : "The server could not stream it",
                     msg, retry)
    }

    Connections {
        target: plexBackend
        function onErrorOccurred(msg) {
            console.log("[Player] Backend error: " + msg)
            if (waiting)
                waitFailed(msg, true)
        }
        // Signed out as a card's player waits for a stream (its token refused
        // and not renewed, so the stream never comes): Root.qml shows no
        // PinAuth over a card, so the wait ends here as a failed one does,
        // and back returns to the card reader. A video playing plays on, and
        // goes back as it ends. In the module itself, Root shows PinAuth in
        // the player's place.
        function onAuthRevoked() { playerRoot.signedOut() }
        function onLogoutComplete() { playerRoot.signedOut() }
        function onStreamUrlReady(url, plexToken) {
            if (pendingNextEpisode) {
                // Stream URL for the auto-advanced next episode just arrived.
                pendingNextEpisode = false
                stoppedReported = false
                playerRoot.streamUrl = url
                playerRoot.plexToken = plexToken
                doStartPlayback(0)
                return
            }
            if (pendingRetryTranscode) {
                pendingRetryTranscode = false
                // The transcode's one audio track and burnt-in subtitle, from
                // 0 (the full timeline): started as a transcode is, mpv seeking
                // to where the direct play got to, else where it was started.
                playerRoot.streamUrl = url
                playerRoot.plexToken = plexToken
                isTranscoding = true
                stoppedReported = false
                doStartPlayback(lastKnownPositionMs > 0 ? lastKnownPositionMs : lastStartMs)
                return
            }
        }

        function onNextEpisodeReady(detail) {
            if (!pendingNextEpisode) return
            // Empty detail → no next episode in the season (a lookup that
            // failed is an error, onErrorOccurred). Fall back to the standard
            // behavior: return to the detail view.
            if (!detail || !detail.ratingKey) {
                // Inside a queue an unplayable entry is skipped instead: one bad
                // item must not end a playlist the user asked to play in full.
                if (playerRoot.requestNextQueueItem()) return
                pendingNextEpisode = false
                goBack()
                return
            }
            playerRoot.advanceToEpisode(detail)
        }
    }

    function signedOut() {
        if (moduleRoot.forCard === true && waiting)
            waitFailed("SIGNED OUT OF PLEX: OPEN THE PLEX MODULE TO SIGN IN", false)
    }

    // Ask the backend for the next item of the queue, if there is one.
    // Returns false when there is no queue or it is exhausted.
    function requestNextQueueItem() {
        if (queue.length === 0 || queueIndex + 1 >= queue.length) return false
        queueIndex++
        askForNext()
        return true
    }

    // The next video looked for: the queue's item at queueIndex, one drawn from
    // the show or season shuffled, or the episode after this one. All three
    // report through nextEpisodeReady, so the advance is the same code path.
    // The loading screen while it is looked for, not the black under it.
    function askForNext() {
        playbackStarted = false
        nextFound = false
        pendingNextEpisode = true
        if (queue.length > 0)
            plexBackend.load_queue_item(queue[queueIndex])
        else if (shuffleScope !== "")
            plexBackend.load_random_episode(shuffleScope)
        else
            plexBackend.load_next_episode(ratingKey)
    }

    // Swap the player's context to the next episode in place (no navigation) and
    // begin playing it from the beginning, carrying over the track languages.
    function advanceToEpisode(detail) {
        ratingKey   = detail.ratingKey
        partKey     = detail.partKey      || ""
        partId      = detail.partId       || ""
        itemTitle   = detail.title        || ""
        itemDurationMs  = detail.duration        || 0
        audioStreams    = detail.audioStreams    || []
        subtitleStreams = detail.subtitleStreams || []
        isTranscoding   = detail.forceTranscode  || false

        // Fresh-start state for the new episode: the loading screen again
        // until its first frame.
        viewOffset           = 0
        resumePoint          = detail.viewOffset || 0
        stoppedReported      = false
        playbackStarted      = false
        lastKnownPositionMs  = 0
        lastKnownDurationMs  = 0
        sessionId            = plexBackend.new_session_id()

        // Repoint the BACK target so exiting returns to THIS episode's detail
        // screen, not the one we auto-advanced from. Item.qml reloads from
        // item.ratingKey, so a minimal item carrying the new keys suffices.
        // A queue was launched with replaceCurrent, so the stack top is the list the
        // queue came from — leave it pointing at the list. Same for a shuffle,
        // whose stack top is the show or season being shuffled: repointing it at
        // an episode would leave a show detail screen rendering an episode.
        if (queue.length === 0 && shuffleScope === "") updateBackItem({
            ratingKey: detail.ratingKey,
            type: detail.type || "episode",
            title: detail.title || "",
            grandparentTitle: detail.grandparentTitle || "",
            parentIndex: detail.parentIndex,
            index: detail.index
        })

        // Match the carried languages onto this episode's stream lists.
        var found = applyCarryLanguages()
        var audioId = (audioStreams[audioIdx] && audioStreams[audioIdx].id) ? audioStreams[audioIdx].id : ""
        var subId   = (subtitleStreams[subtitleIdx] && subtitleStreams[subtitleIdx].id) ? subtitleStreams[subtitleIdx].id : "0"
        selectedAudioId    = audioId
        selectedSubtitleId = subId

        // Persist the chosen tracks to Plex, so the next play of this episode
        // anywhere remembers them (mirrors Item.qml's behavior before playback).
        // Skipped when this session doesn't write back to Plex, and for every
        // card (moduleRoot.forCard), shuffled or not: CardPlay.qml skips the
        // same call for a card's first item, since a card tap must not rewrite
        // the server's stored tracks, and the languages carried onto the items
        // after it are a match, not a user choice — the transcode gets its
        // stream IDs from request_transcode's query either way. So does an episode
        // without the language chosen: what it plays with instead is no choice.
        if (trackProgress && moduleRoot.forCard !== true && partId) {
            if (found.audio && audioId) plexBackend.set_audio_stream(audioId, partId)
            if (found.subtitle) plexBackend.set_subtitle_stream(subId, partId)
        }

        // Both paths resolve through onStreamUrlReady, which checks this flag.
        // Direct play answers at once, so the flag must be set first.
        nextFound = true
        pendingNextEpisode = true
        plexBackend.start_stream(detail, sessionId, audioId, subId)
    }

    Connections {
        target: mpvController

        function onPlaybackEnded(finalPositionMs, finalDurationMs, reason) {
            if (reason === "failed") {
                if (!isTranscoding && !mpvController.playerFailed) {
                    // Direct play failed (e.g. HTTP 500 from PMS on WAN). Retry
                    // transparently with transcoding at the same resume offset.
                    requestTranscode()
                } else {
                    // The transcode failed too, or mpv itself did (not
                    // installed, say), which no transcode mends: reported
                    // stopped, so Plex doesn't keep the session and its
                    // transcode playing, then why, with RETRY.
                    reportStopped(finalPositionMs, finalDurationMs)
                    failure.showMpv(true)
                }
                return
            }

            // Both a natural end ("eof") and a user quit ("stopped") mark the item
            // stopped in Plex. A natural end only *attempts* to auto-advance, and
            // only when the user has autoplay enabled — and even then it's just a
            // request: load_next_episode returns an empty detail when there is no
            // next episode (a movie, or the last episode of a season), in which case
            // onNextEpisodeReady falls back to goBack(). Everything else returns to
            // the detail view here.
            reportStopped(finalPositionMs, finalDurationMs)
            if (reason === "eof" && queue.length > 0) {
                // A queue advances regardless of the autoplay setting: playing the
                // whole set is what the user selected. Exhausted → back to the list.
                if (requestNextQueueItem()) return
                goBack()
                return
            }
            if (reason === "eof" && autoplayNext) {
                askForNext()
                return
            }
            goBack()
        }
    }

    // Where this item has got to, every ten seconds: only while it plays.
    // Another video left playing behind the menus (Transparent Background)
    // moves mpvController.position too, and that is not this item's.
    Timer {
        interval: 10000
        repeat:   true
        running:  playbackStarted && !waiting
        onTriggered: {
            if (trackProgress && mpvController.position > 0)
                plexBackend.update_timeline(ratingKey, partKey, "playing",
                                            mpvController.position, mpvController.duration)
        }
    }

    Component.onCompleted: {
        initStreamIndices()
        // Nothing to play: back out, a tick later (the router isn't
        // listening for goBack yet), rather than stand on a black screen
        // with no video to end it.
        if (streamUrl === "") {
            Qt.callLater(playerRoot.goBack)
            return
        }
        resumeSetting = appCore.get_setting(moduleRoot.moduleId, "resume_playback") || "ask"
        autoplayNext  = allowAutoplay && root.settingOn(moduleRoot.moduleId, "autoplay_next_episode", false)

        // Never ("no"): from the beginning; Ask: asked where there is a
        // resume point; Always ("yes"): from it.
        if (resumeSetting === "no") {
            doStartPlayback(0)
        } else if (resumeSetting === "ask" && viewOffset > 0) {
            resumePrompt.open()
        } else {
            doStartPlayback(viewOffset)
        }
    }

    // Safety net: the view gone with its video not reported stopped (the
    // app quit, PinAuth in its place, back from the resume question), or
    // Plex shows it playing until the server times the session out. The
    // guard in reportStopped prevents double-reporting.
    Component.onDestruction: {
        if (streamUrl !== "")
            reportStopped(lastKnownPositionMs, lastKnownDurationMs)
    }

    Rectangle {
        anchors.fill: parent
        color: "black"

        // Shown while mpv launches and buffers the stream (before its window
        // takes over). Hidden once the first position update arrives, or while
        // the resume prompt is up.
        LoadingScreen {
            anchors.fill: parent
            source: moduleRoot.moduleName
            startMs: playerRoot.lastStartMs
            durationMs: playerRoot.itemDurationMs || playerRoot.lastKnownDurationMs
            visible: streamUrl !== "" && !resumePrompt.visible && !playbackStarted && !failure.visible
        }
    }

    // Where to start a video with a resume point, while Resume Playback
    // asks: back leaves.
    ChoiceOverlay {
        id: resumePrompt
        anchors.fill: parent
        promptText: "Resume playback?"
        subtitleText: itemTitle
        choices: [{ label: "Resume from " + root.formatTime(viewOffset), action: "resume" },
                  { label: "Start from the beginning", action: "start" }]
        onClosed: playerRoot.forceActiveFocus()
        onActivated: function(action) { playerRoot.doStartPlayback(action === "resume" ? viewOffset : 0) }
        onCanceled: playerRoot.goBack()
    }

    PlaybackNotice {
        id: failure
        onRetried: playerRoot.retryPlayback()
        onDismissed: playerRoot.goBack()
    }
}
