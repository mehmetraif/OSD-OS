import QtQuick

// A film's or an episode's page, Jellyfin's and Emby's: PLAY (or resume), and
// the audio and subtitle tracks it plays with. A module's Item.qml is this with
// its backend (see MediaServerLibraries).
FocusScope {
    id: detailRoot

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    // The module's backend (an EmbyApiBackend: jellyfinBackend, embyBackend),
    // which its view file names.
    property var backend: null

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var item: navParams.item || {}
    property string libraryName: navParams.libraryName || ""

    // Loaded detail from backend
    property var detail: null

    // Focus rows: 0=play button, 1=audio, 2=subtitles
    property int focusRow: 0

    // True from when PLAY is pressed until we navigate to the Player (or error out).
    property bool isLaunching: false

    // Current stream selections
    // audioIdx is a 0-based index into detail.audioStreams.
    // subtitleIdx is 0 for Off, otherwise a 1-based index into detail.subtitleStreams
    // (so detail.subtitleStreams[subtitleIdx - 1] is the active subtitle).
    property int audioIdx: 0
    property int subtitleIdx: 0

    function durationStr(ms) {
        if (!ms) return ""
        var totalMin = Math.floor(ms / 60000)
        var h = Math.floor(totalMin / 60)
        var m = totalMin % 60
        if (h > 0) return h + "HR:" + (m < 10 ? "0" : "") + m + "MIN"
        return m + "MIN"
    }

    function selectedAudioId() {
        if (!detail || !detail.audioStreams || detail.audioStreams.length === 0) return ""
        return detail.audioStreams[audioIdx].id || ""
    }

    function selectedSubtitleId() {
        if (subtitleIdx === 0) return ""
        if (!detail || !detail.subtitleStreams || detail.subtitleStreams.length === 0) return ""
        return detail.subtitleStreams[subtitleIdx - 1].id || ""
    }

    function selectedStreamIdx(type) {
        var id = (type === "audio") ? selectedAudioId() : selectedSubtitleId()
        return id ? parseInt(id) : -1
    }

    // Persisted selection so onItemLoaded doesn't wipe it
    property bool hasRestoredState: false
    // Set true when the user manually changes a track via arrow keys, so the
    // async onServerLanguagePreferencesReady doesn't override their choice, and
    // so that only a choice is kept for the next item (saveChosenTracks).
    property bool userChangedAudio: false
    property bool userChangedSubtitles: false

    // Server-side language preferences — fetched on first load as fallback
    property string serverAudioLang: ""
    property string serverSubLang: ""
    property string serverSubMode: ""   // Default | Smart | Always | OnlyForced | None
    property bool serverPrefsLoaded: false

    Connections {
        target: backend

        function onItemLoaded(d) {
            // Not the item, for the last one asked for, this one (a proxy's
            // sign-in page).
            if (!d.itemId && !detailRoot.detail) {
                loadFailed.show("The server did not send its details", "", true)
                return
            }
            // The item left for this one, answering late: not this screen's.
            if (d.itemId !== detailRoot.item.itemId) return
            // Its own, after an error that was another request's.
            if (loadFailed.visible) loadFailed.close()
            detailRoot.detail = d
            // Fetch server-side preferences on first load
            if (!serverPrefsLoaded) {
                serverPrefsLoaded = true
                backend.load_server_preferences()
            }
            // Only apply defaults if not already restored from Player return
            if (!hasRestoredState && !restorePlayed(d)) {
                detailRoot.audioIdx = 0
                detailRoot.subtitleIdx = 0
            } else {
                // Within this item's, whose file may have changed meanwhile.
                detailRoot.audioIdx = Math.min(detailRoot.audioIdx, Math.max(0, (d.audioStreams || []).length - 1))
                detailRoot.subtitleIdx = Math.min(detailRoot.subtitleIdx, (d.subtitleStreams || []).length)
            }
            detailRoot.userChangedAudio = false
            detailRoot.userChangedSubtitles = false
        }

        function onServerLanguagePreferencesReady(audioLang, subLang, subMode) {
            serverAudioLang = audioLang
            serverSubLang   = subLang
            serverSubMode   = subMode
            // Only apply server prefs if the user hasn't manually changed a track
            // (otherwise the async response would override their arrow-key choice).
            if (detailRoot.detail && !hasRestoredState && !detailRoot.userChangedAudio
                    && !detailRoot.userChangedSubtitles) {
                detailRoot.applyLanguagePreferences(detailRoot.detail)
            }
        }

        function onStreamUrlReady(url, playMethod, subtitlesBeside) {
            // Only the stream this screen asked for, not one asked for
            // elsewhere that answers while it is open.
            if (!detailRoot.isLaunching || !detailRoot.detail) return
            var d = detailRoot.detail

            detailRoot.navigateTo("Player.qml", {
                streamUrl: url,
                playMethod: playMethod,
                subtitlesBeside: subtitlesBeside,
                itemId: d.itemId,
                mediaSourceId: d.mediaSourceId || d.itemId,
                title: d.title,
                viewOffset: d.viewOffset || 0,
                duration: d.duration || 0,
                audioStreams: d.audioStreams || [],
                subtitleStreams: d.subtitleStreams || [],
                selectedAudioId: detailRoot.selectedAudioId(),
                selectedSubtitleId: detailRoot.selectedSubtitleId()
            }, { itemId: d.itemId, subtitleIdx: subtitleIdx, audioIdx: audioIdx })
        }

        function onErrorOccurred(msg) {
            console.log("[" + moduleRoot.moduleName + " Item] Error: " + msg)
            // The stream PLAY asked for won't come: said so. Nor will the
            // page, with nothing of it come yet (a server restarting): said
            // so too, where it read LOADING... for good.
            if (detailRoot.isLaunching)
                failure.show("The server could not stream it", msg, false)
            else if (!detailRoot.detail && !loadFailed.visible)
                loadFailed.show("The server did not send its details", msg, true)
            detailRoot.isLaunching = false
        }
    }

    // The tracks autoplay played this episode with, by their ids: the Player
    // names them on the item it returns to (its updateBackItem). False for an
    // item opened any other way.
    function restorePlayed(d) {
        if (item.playedAudioId === undefined) return false
        var place = function(streams, id) {
            return (streams || []).findIndex(function(s) { return String(s.id) === item[id] })
        }
        audioIdx = Math.max(0, place(d.audioStreams, "playedAudioId"))
        subtitleIdx = place(d.subtitleStreams, "playedSubtitleId") + 1
        hasRestoredState = true
        return true
    }

    Component.onCompleted: {
        if (item.itemId) backend.load_item_detail(item.itemId)
        focusRow = 0
        // Restore previous audio/subtitle selection when returning from Player.
        // By their places, so of this item alone: autoplay may have gone on to
        // an episode whose tracks are in another order (its own are restored
        // as it loads, restorePlayed()).
        if (navListState.itemId !== undefined && navListState.itemId === item.itemId) {
            subtitleIdx = navListState.subtitleIdx || 0
            audioIdx = navListState.audioIdx || 0
            hasRestoredState = true
        }
    }

    focus: true

    // The rows ▲ ▼ step through, round the ends: PLAY, then Audio and
    // Subtitles where they show (each only with streams of its kind).
    function shownRows() {
        var rows = [0]
        if (detail && detail.audioStreams && detail.audioStreams.length > 0) rows.push(1)
        if (detail && detail.subtitleStreams && detail.subtitleStreams.length > 0) rows.push(2)
        return rows
    }
    function stepRow(delta) {
        var rows = shownRows()
        var at = Math.max(0, rows.indexOf(focusRow))
        focusRow = rows[(at + delta + rows.length) % rows.length]
    }
    Keys.onUpPressed: {
        if (isLaunching) return
        if (detail) stepRow(-1)
    }
    Keys.onDownPressed: {
        if (isLaunching) return
        if (detail) stepRow(1)
    }
    // Debounce: batch rapid arrow-key changes into a single backend save
    // to reduce QML→C++ cross-context calls that can crash on Pi.
    Timer {
        id: debounceSaveTimer
        interval: 200
        repeat: false
        onTriggered: saveChosenTracks()
    }

    Keys.onLeftPressed: {
        if (isLaunching) return
        if (!detail) return
        if (focusRow === 1 && detail.audioStreams && detail.audioStreams.length > 1) {
            audioIdx = (audioIdx - 1 + detail.audioStreams.length) % detail.audioStreams.length
            userChangedAudio = true
            debounceSaveTimer.restart()
        } else if (focusRow === 2 && detail.subtitleStreams && detail.subtitleStreams.length > 0) {
            subtitleIdx = (subtitleIdx - 1 + (detail.subtitleStreams.length + 1)) % (detail.subtitleStreams.length + 1)
            userChangedSubtitles = true
            debounceSaveTimer.restart()
        }
    }
    Keys.onRightPressed: {
        if (isLaunching) return
        if (!detail) return
        if (focusRow === 0 && adder.available(moduleRoot.moduleId)) {
            adder.offer(moduleRoot.moduleId, detail)
        } else if (focusRow === 1 && detail.audioStreams && detail.audioStreams.length > 1) {
            audioIdx = (audioIdx + 1) % detail.audioStreams.length
            userChangedAudio = true
            debounceSaveTimer.restart()
        } else if (focusRow === 2 && detail.subtitleStreams && detail.subtitleStreams.length > 0) {
            subtitleIdx = (subtitleIdx + 1) % (detail.subtitleStreams.length + 1)
            userChangedSubtitles = true
            debounceSaveTimer.restart()
        }
    }
    Keys.onReturnPressed: {
        if (isLaunching) return
        if (focusRow === 0 && detail) {
            isLaunching = true
            // Kept before playback starts, for the next item.
            saveChosenTracks()
            // get_playback_url() reports the playback Start to the server once
            // PlaybackInfo resolves (so session id + play method are correct).
            backend.get_playback_url(detail.itemId, detail.mediaSourceId || detail.itemId,
                                     detailRoot.selectedStreamIdx("audio"),
                                     detailRoot.selectedStreamIdx("subtitle"))
        }
    }
    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            saveChosenTracks()
            // A stream still on its way is dropped as it comes, and not
            // reported to the server as playing.
            if (isLaunching)
                backend.cancel_playback_url()
            goBack()
            event.accepted = true
        }
    }

    // Safety net: the choice kept when the view is destroyed (navigating
    // back) before the timer's turn.
    Component.onDestruction: saveChosenTracks()

    // ------------------------------------------------------------------
    // Language display — uses the server's own DisplayTitle when available
    // ------------------------------------------------------------------

    function streamLabel(stream) {
        if (!stream) return ""
        if (stream.displayTitle) return stream.displayTitle
        if (stream.title) return stream.title
        return stream.language || stream.codec || ""
    }

    // ------------------------------------------------------------------
    // Language preferences
    // ------------------------------------------------------------------

    // Returns the 1-based subtitleIdx (0 = off) for the first stream matching pred.
    function firstSub(subs, pred) {
        for (var i = 0; i < subs.length; i++) {
            if (pred(subs[i])) return i + 1
        }
        return 0
    }

    // Mirrors the server's MediaStreamSelector.GetDefaultSubtitleStreamIndex so the
    // preselected track matches what a native client would pick for the user's
    // server-side SubtitleMode. Returns a 1-based subtitleIdx (0 = off).
    function pickSubtitle(subs, prefLang, mode, audioLang) {
        if (!subs || subs.length === 0) return 0
        if (mode === "None") return 0

        var idx = 0
        if (mode === "Smart") {
            // Embedded forced/default first; otherwise load preferred-language subs
            // only when the spoken audio differs from the preferred language.
            idx = firstSub(subs, function(s) { return s.forced || s.selected })
            if (idx === 0 && prefLang && audioLang !== prefLang)
                idx = firstSub(subs, function(s) { return !s.forced && s.language === prefLang })
        } else if (mode === "Always") {
            idx = firstSub(subs, function(s) { return !s.forced && s.language === prefLang })
        } else if (mode === "OnlyForced") {
            idx = firstSub(subs, function(s) { return s.forced })
        } else {
            // "Default" (and any empty/unknown value): embedded forced/default only.
            idx = firstSub(subs, function(s) { return s.forced || s.selected })
        }

        // Final fallback (all modes except None): forced subs matching the audio language.
        if (idx === 0)
            idx = firstSub(subs, function(s) { return s.forced && s.language === audioLang })
        return idx
    }

    // The tracks the user changed, kept for the next item. Not the others: a
    // film without the preferred language opens on another one, which is no
    // choice of the user's and leaves the preference as it was.
    function saveChosenTracks() {
        if (!detail) return
        if (userChangedAudio)
            backend.remember_audio(detail.audioStreams || [], audioIdx)
        if (userChangedSubtitles)
            backend.remember_subtitle(detail.subtitleStreams || [], subtitleIdx - 1)
    }

    function applyLanguagePreferences(d) {
        if (!d) return

        var savedAudioLangIdx = backend.get_last_audio_lang_idx()
        var savedSubLangIdx   = backend.get_last_sub_lang_idx()

        // Audio: server language preference > same-language index match > IsDefault > first.
        var audioLang = ""
        if (d.audioStreams && d.audioStreams.length > 0) {
            var ai = -1
            if (serverAudioLang) {
                // Collect all streams with the target language
                var candidates = []
                for (var i = 0; i < d.audioStreams.length; i++) {
                    if (d.audioStreams[i].language === serverAudioLang)
                        candidates.push(i)
                }
                if (candidates.length > 0) {
                    // Use saved language-group index when valid
                    if (savedAudioLangIdx >= 0 && savedAudioLangIdx < candidates.length)
                        ai = candidates[savedAudioLangIdx]
                    else
                        ai = candidates[0] // fall back to first
                }
            }
            if (ai < 0) {
                for (var k = 0; k < d.audioStreams.length; k++) {
                    if (d.audioStreams[k].selected) { ai = k; break }
                }
            }
            if (ai < 0) ai = 0
            detailRoot.audioIdx = ai
            audioLang = d.audioStreams[ai].language || ""
        }

        // Subtitles: follow the server's SubtitleMode, keyed off the chosen audio,
        // with saved language-group index to pick the exact track.
        var subPick = pickSubtitle(d.subtitleStreams, serverSubLang, serverSubMode, audioLang)
        if (subPick > 0 && serverSubLang) {
            var subCandidates = []
            for (var si = 0; si < d.subtitleStreams.length; si++) {
                if (d.subtitleStreams[si].language === serverSubLang)
                    subCandidates.push(si)
            }
            if (subCandidates.length > 0) {
                if (savedSubLangIdx >= 0 && savedSubLangIdx < subCandidates.length)
                    subPick = subCandidates[savedSubLangIdx] + 1
            }
        }
        detailRoot.subtitleIdx = subPick
    }

    // ---
    // UI
    // ---

    // Header
    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: libraryName
    }

    // Loading Indicator
    Text {
        textFormat: Text.PlainText
        visible: !detail
        text: "LOADING..."
        color: root.primaryColor
        font.family: root.globalFont
        anchors.centerIn: parent
        font.pixelSize: root.sh * 0.05 //24
    }

    // Body
    Item {
        visible: detail !== null
        anchors.top: parent.top
        anchors.left: parent.left
        // The pane, where every view has its list (the page is in no frame).
        anchors.topMargin: root.listY
        anchors.leftMargin: root.paneX
        width: root.paneWidth
        height: root.tallListHeight
        clip: true

        Row {
            id: itemDetails
            height: root.sh * 0.35 //168
            spacing: root.sw * 0.0375 //24

            // PLAY / RSUM button
            Rectangle {
                id: playButton
                color: focusRow === 0 ? root.primaryColor : root.surfaceColor
                border.color: root.primaryColor
                width: root.sw * 0.1875 //120
                height: root.sh * 0.1166667 //56
                border.width: root.sh * 0.003125 //2

                Text {
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: (detail && detail.viewOffset > 0) ? "RSUM \u25BA" : "PLAY \u25BA"
                    color: focusRow === 0 ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    font.pixelSize: root.sh * 0.05 //24
                }
            }

            Column {
                topPadding: root.sh * 0.0083333 //4
                width: root.sw * 0.54375 //348
                spacing: root.sh * 0.0166667 //8

                // Name
                Text {
                    textFormat: Text.PlainText
                    text: item.title || ""
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    elide: Text.ElideRight
                    width: parent.width
                    font.pixelSize: root.sh * 0.05 //24
                }

                // Year & Duration / Episode identifier
                Text {
                    textFormat: Text.PlainText
                    text: {
                        if (!detail) return ""
                        if (item.type === "episode") {
                            var sNum = (item.parentIndex != null) ? item.parentIndex : "?"
                            var eNum = (item.index || item.index === 0) ? item.index : "?"
                            return "S" + sNum + "E" + eNum + ": " + item.title
                        }
                        var parts = []
                        if (detail.year) parts.push(String(detail.year))
                        if (detail.duration) parts.push(durationStr(detail.duration))
                        return parts.join(" - ")
                    }
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    elide: Text.ElideRight
                    width: parent.width
                    font.pixelSize: root.noteText //16
                }

                // Summary
                ScrolledLines {
                    id: summaryContainer
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: root.sh * 0.1375 //66
                    text: detail ? detail.overview : ""
                    color: root.primaryColor
                    font.pixelSize: root.smallText //14
                }
            }
        }

        // Playback Settings
        Text {
            id: pbSettingsLabel
            textFormat: Text.PlainText
            text: "Playback Settings:"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            anchors.top: itemDetails.bottom
            anchors.topMargin: root.sh * 0.0145833 //7
            leftPadding: root.sw * 0.009375 //6
            rightPadding: root.sw * 0.009375 //6
            font.pixelSize: root.smallText //14
        }

        // AUDIO row
        Item {
            id: audioRow
            visible: detail && detail.audioStreams && detail.audioStreams.length > 0
            anchors.top: pbSettingsLabel.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: root.sh * 0.0145833 //7
            height: root.menuRowHeight

            Rectangle {
                anchors.fill: parent
                color: focusRow === 1 ? root.primaryColor : "transparent"
            }

            Text {
                textFormat: Text.PlainText
                text: "Audio"
                color: focusRow === 1 ? root.surfaceColor : root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                anchors.verticalCenter: parent.verticalCenter
                anchors.left: parent.left
                anchors.leftMargin: root.sw * 0.009375 //6
                font.pixelSize: root.sh * 0.0416667 //20
            }

            Row {
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: root.sw * 0.009375 //6
                spacing: root.sw * 0.00625 //4

                Text {
                    textFormat: Text.PlainText
                    text: "\u25C4"
                    color: focusRow === 1 ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: root.sh * 0.0375 //18
                }
                ScrolledText {
                    id: audioValueClip
                    width: root.sw * 0.25 //160
                    height: parent.height
                    on: focusRow === 1
                    elides: false
                    text: (detail && detail.audioStreams && detail.audioStreams[audioIdx])
                          ? streamLabel(detail.audioStreams[audioIdx]) : ""
                    color: focusRow === 1 ? root.surfaceColor : root.primaryColor
                    font.pixelSize: root.sh * 0.0416667 //20
                }
                Text {
                    textFormat: Text.PlainText
                    text: "\u25BA"
                    color: focusRow === 1 ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: root.sh * 0.0375 //18
                }
            }
        }

        // SUBTITLES row
        Item {
            id: subtitleRow
            visible: detail && detail.subtitleStreams && detail.subtitleStreams.length > 0
            anchors.top: audioRow.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            height: root.menuRowHeight

            Rectangle {
                anchors.fill: parent
                color: focusRow === 2 ? root.primaryColor : "transparent"
            }

            Text {
                textFormat: Text.PlainText
                text: "Subtitles"
                color: focusRow === 2 ? root.surfaceColor : root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: root.sw * 0.009375 //6
                font.pixelSize: root.sh * 0.0416667 //20
            }

            Row {
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: root.sw * 0.009375 //6
                spacing: root.sw * 0.00625 //4

                Text {
                    textFormat: Text.PlainText
                    text: "\u25C4"
                    color: focusRow === 2 ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: root.sh * 0.0375 //18
                }
                ScrolledText {
                    id: subtitleValueClip
                    width: root.sw * 0.25 //160
                    height: parent.height
                    on: focusRow === 2
                    elides: false
                    text: {
                        if (subtitleIdx === 0) return "Off"
                        if (detail && detail.subtitleStreams && detail.subtitleStreams[subtitleIdx - 1])
                            return streamLabel(detail.subtitleStreams[subtitleIdx - 1])
                        return ""
                    }
                    color: focusRow === 2 ? root.surfaceColor : root.primaryColor
                    font.pixelSize: root.sh * 0.0416667 //20
                }
                Text {
                    textFormat: Text.PlainText
                    text: "\u25BA"
                    color: focusRow === 2 ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: root.sh * 0.0375 //18
                }
            }
        }
    }

    // Footer. On PLAY, right puts the video on a playlist.
    HintBar {
        id: footer
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE",
                             focusRow === 0 ? (adder.available(moduleRoot.moduleId) ? "browse:PLAYLIST" : "") : "change:CHANGE",
                             "select:SELECT"])
    }

    // Right on PLAY: the video on one of the app's playlists.
    PlaylistAdder {
        id: adder
        anchors.fill: parent
        z: 50
        onClosed: detailRoot.forceActiveFocus()
    }

    // Launch overlay — covers the detail screen while the stream URL is prepared.
    // The loading screen draws its own ground.
    Item {
        anchors.fill: parent
        visible: isLaunching
        z: 100

        LoadingScreen {
            anchors.fill: parent
            source: moduleRoot.moduleName
            // Where it is and how long it is, as the server says.
            startMs: detailRoot.detail ? (detailRoot.detail.viewOffset || 0) : 0
            durationMs: detailRoot.detail ? (detailRoot.detail.duration || 0) : 0
        }

        HintBar {
            text: root.hints.back + ":CANCEL"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.sh * 0.1041667 //50
        }
    }

    // The stream PLAY asked for, refused by the server: why, and back to the
    // details.
    PlaybackNotice {
        id: failure
        z: 101
    }

    // The page that didn't come: why, select to ask again, back to leave.
    PlaybackNotice {
        id: loadFailed
        objectName: "loadFailed"
        title: "Can't load it"
        z: 101
        onRetried: if (detailRoot.item.itemId) detailRoot.backend.load_item_detail(detailRoot.item.itemId)
        onDismissed: detailRoot.goBack()
    }
}
