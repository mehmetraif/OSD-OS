import QtQuick
import "Rows.js" as Rows

// Series landing — show context + season list. Mirrors the Plex ItemShow flow:
// ItemShow → ItemSeason → Item. Jellyfin's and Emby's: a module's ItemShow.qml
// is this with its backend (see MediaServerLibraries).
FocusScope {
    id: showRoot

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    // The module's backend (an EmbyApiBackend: jellyfinBackend, embyBackend),
    // which its view file names.
    property var backend: null

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var item: navParams.item || {}
    property string libraryName: navParams.libraryName || ""

    property var seasons: []
    property bool isLoading: false

    // Focus rows: 0 = play button, 1 = season list
    property int focusRow: 0

    // PLAY flow state: waiting for the series' next-up episode, then (on empty)
    // for the first season's episodes as a fallback.
    property bool playPending: false
    property bool fallbackPlay: false

    Connections {
        target: backend

        function onSeasonsLoaded(loadedItems) {
            // Its own, after an error that was another request's.
            if (loadFailed.visible) loadFailed.close()
            showRoot.isLoading = false
            showRoot.seasons = Rows.all(loadedItems)
            if (loadedItems.length > 0) {
                var restore = (navListState.currentIndex !== undefined) ? navListState.currentIndex : 0
                seasonList.currentIndex = Math.min(restore, loadedItems.length - 1)
                if (navListState.focusRow === 1) focusRow = 1
                seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
            }
        }

        // PLAY: the server's resume-or-next-unwatched episode for this series.
        function onSeriesNextUpReady(detail) {
            if (!showRoot.playPending) return
            if (detail && detail.itemId) {
                showRoot.playPending = false
                showRoot.navigateTo("Item.qml", { item: detail, libraryName: showRoot.libraryName }, {})
            } else {
                // Never-started series → fall back to the first real season's first episode.
                showRoot.fallbackPlay = true
                var s0 = null
                for (var i = 0; i < showRoot.seasons.length; i++) {
                    if (showRoot.seasons[i].index >= 1) { s0 = showRoot.seasons[i]; break }
                }
                if (!s0) s0 = showRoot.seasons[0]
                if (s0) backend.load_episodes(showRoot.item.itemId, s0.itemId)
                else { showRoot.playPending = false }
            }
        }

        function onEpisodesLoaded(eps) {
            if (!showRoot.fallbackPlay) return
            showRoot.fallbackPlay = false
            showRoot.playPending = false
            if (eps.length > 0)
                showRoot.navigateTo("Item.qml", { item: Rows.at(eps, 0), libraryName: showRoot.libraryName }, {})
            else
                playFailed.show("This show has no episodes", "", false)
        }

        // Said, not only logged: the seasons that didn't come (LOADING...
        // for good), or the episode PLAY looked for (PLAY did nothing).
        function onErrorOccurred(msg) {
            console.log("[" + moduleRoot.moduleName + " Show] Error: " + msg)
            if (showRoot.isLoading && !loadFailed.visible)
                loadFailed.show("The server did not send its seasons", msg, true)
            else if (showRoot.playPending)
                playFailed.show("The server did not say which episode is next", msg, false)
            showRoot.isLoading = false
            showRoot.playPending = false
            showRoot.fallbackPlay = false
        }
    }

    Component.onCompleted: {
        isLoading = true
        focusRow = 0
        if (item.itemId) backend.load_seasons(item.itemId)
    }

    focus: true

    // The season under the mouse becomes the cursor's (Main.qml's
    // followPointer()).
    function hoverRow(index) {
        seasonList.currentIndex = index
        focusRow = 1
    }

    Keys.onUpPressed: {
        if (focusRow === 0) {
            if (seasons.length === 0) return   // nothing to move focus into
            seasonList.currentIndex = seasons.length - 1
            focusRow = 1
        } else {
            if (seasons.length === 0) return
            if (focusRow === 1) {
                if (seasonList.currentIndex > 0) seasonList.currentIndex--
                else focusRow = 0
            }
        }
        seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
    }
    Keys.onDownPressed: {
        if (focusRow === 0) {
            seasonList.currentIndex = 0
            if (seasons.length > 0) focusRow = 1
        } else {
            if (seasons.length === 0) return
            if (seasonList.currentIndex < seasons.length - 1) seasonList.currentIndex++
            else seasonList.currentIndex = focusRow = 0
        }
        seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
    }
    Keys.onReturnPressed: {
        if (focusRow === 0) {
            if (seasons.length === 0 || playPending) return
            playPending = true
            backend.load_series_next_up(item.itemId)
        } else {
            var season = seasons[seasonList.currentIndex]
            if (!season) return
            showRoot.navigateTo("ItemSeason.qml", {
                item: season,
                seriesId: item.itemId,
                showTitle: item.title,
                libraryName: libraryName
            }, { currentIndex: seasonList.currentIndex, focusRow: 1 })
        }
    }
    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            goBack()
            event.accepted = true
        }
    }

    // ---
    // UI
    // ---

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: libraryName
    }

    Text {
        textFormat: Text.PlainText
        visible: isLoading
        text: "LOADING..."
        color: root.primaryColor
        font.family: root.globalFont
        anchors.centerIn: parent
        font.pixelSize: root.sh * 0.05 //24
    }

    Item {
        visible: !isLoading
        anchors.top: parent.top
        anchors.left: parent.left
        // The pane, where every view has its list (the page is in no frame).
        anchors.topMargin: root.listY
        anchors.leftMargin: root.paneX
        width: root.paneWidth
        height: root.tallListHeight
        clip: true

        Row {
            id: showDetails
            height: root.sh * 0.2916667 //140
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
                    text: (item.viewOffset && item.viewOffset > 0) ? "RSUM ►" : "PLAY ►"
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

                // Year & season count
                Text {
                    textFormat: Text.PlainText
                    text: {
                        var parts = []
                        var sc = seasons.length
                        if (item.year) parts.push(String(item.year))
                        if (sc > 0) parts.push(sc + (sc === 1 ? " SEASON" : " SEASONS"))
                        return parts.join(" - ")
                    }
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    elide: Text.ElideRight
                    width: parent.width
                    font.pixelSize: root.noteText //16
                }

                ScrolledLines {
                    id: summaryContainer
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: root.sh * 0.1375 //66
                    text: item.overview || ""
                    color: root.primaryColor
                    font.pixelSize: root.smallText //14
                }
            }
        }

        // Seasons
        Text {
            id: seasonListLabel
            textFormat: Text.PlainText
            anchors.top: showDetails.bottom
            text: "Seasons:"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            anchors.topMargin: root.sh * 0.0145833 //7
            leftPadding: root.sw * 0.009375 //6
            rightPadding: root.sw * 0.009375 //6
            font.pixelSize: root.smallText //14
        }

        ListView {
            id: seasonList
            model: seasons
            anchors.top: seasonListLabel.bottom
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: root.sh * 0.0145833 //7
            height: root.sh * 0.175 + root.hintRoom //84
            clip: true

            delegate: Item {
                width: seasonList.width
                height: root.menuRowHeight

                ScrolledText {
                    id: textClip
                    width: Math.min(implicitWidth, seasonList.width)
                    height: parent.height
                    on: seasonList.currentIndex === index && focusRow === 1
                    elides: false
                    text: {
                        var label = modelData.title || ("Season " + modelData.index)
                        var count = modelData.leafCount || 0
                        if (count > 0) label += " (" + count + " episodes)"
                        return label
                    }
                    color: (seasonList.currentIndex === index && focusRow === 1)
                           ? root.cursorInk : root.primaryColor
                    font.pixelSize: root.sh * 0.05 //24
                    textItem.topPadding: root.sh * 0.0041667 //2
                    textItem.leftPadding: root.sw * 0.009375 //6
                    textItem.rightPadding: root.sw * 0.009375 //6
                    textItem.bottomPadding: root.sh * 0.00625 //3

                    Rectangle {
                        z: -1
                        color: root.cursorColor
                        anchors.fill: textClip.textItem
                        visible: seasonList.currentIndex === index && focusRow === 1
                    }
                }
            }
        }
    }

    // Footer
    HintBar {
        id: footer
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE", "select:SELECT"])
    }

    // The seasons that didn't come: why, select to ask again, back to leave.
    PlaybackNotice {
        id: loadFailed
        objectName: "loadFailed"
        title: "Can't load the show"
        z: 100
        onRetried: {
            showRoot.isLoading = true
            showRoot.backend.load_seasons(showRoot.item.itemId)
        }
        onDismissed: showRoot.goBack()
    }

    // PLAY that found nothing to play: why, and back to the show.
    PlaybackNotice {
        id: playFailed
        objectName: "playFailed"
        title: "Can't play"
        z: 100
    }
}
