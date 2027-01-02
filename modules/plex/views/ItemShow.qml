import QtQuick
import Components

FocusScope {
    id: showRoot

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var item: navParams.item || {}
    property string libraryName: navParams.libraryName || ""

    property var seasons: []
    property bool isLoading: false

    // Extras attached to this show (trailers, behind the scenes, …)
    property var extras: []
    readonly property bool hasExtras: extras.length > 0

    // Drives both the play button's PLAY/RSUM label and the wording of the
    // matching choice in the play prompt — one expression, two consumers.
    readonly property bool resumeAvailable: (item.viewOffset || 0) > 0

    // Focus rows: 0 = play button, 1 = extras (when hasExtras),
    // 4 = write NFC card (when a reader is present), 2 = season list.
    // The NFC row is 4 rather than 3 so the existing saved-focus restores, which
    // compare against literal row numbers, keep working untouched.
    property int focusRow: 0

    // When true, the next childrenLoaded signal carries episodes to play, not seasons to display
    property bool playOnLoad: false
    property bool waitingForOnDeck: false

    property color baseColor: root.primaryColor

    Connections {
        target: plexBackend

        function onChildrenLoaded(loadedItems) {
            if (showRoot.playOnLoad) {
                showRoot.playOnLoad = false
                showRoot.playBestEpisodeFromList(loadedItems)
            } else {
                showRoot.isLoading = false
                showRoot.seasons = Rows.all(loadedItems)
                if (loadedItems.length > 0) {
                    var restore = (navListState.currentIndex !== undefined) ? navListState.currentIndex : 0
                    seasonList.currentIndex = Math.min(restore, loadedItems.length - 1)
                    if (navListState.focusRow === 2) focusRow = 2
                    seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
                }
            }
        }

        function onExtrasLoaded(items) {
            showRoot.extras = items
            if (navListState.focusRow === 1 && items.length > 0) focusRow = 1
        }

        function onInProgressEpisodeLoaded(episodeItem) {
            if (!showRoot.waitingForOnDeck) return
            showRoot.waitingForOnDeck = false
            if (episodeItem && episodeItem.ratingKey) {
                // Found an in-progress episode — RSUM it directly
                showRoot.navigateTo("Item.qml", { item: episodeItem, libraryName: showRoot.libraryName }, {})
            } else {
                // No in-progress episode — fall back to first-unwatched logic
                showRoot.startPlayFallback()
            }
        }

        function onErrorOccurred(msg) {
            // Told only of what this page waits for: the seasons, or the
            // episode PLAY looks for.
            var waited = showRoot.isLoading || showRoot.findingEpisode
            var title = showRoot.findingEpisode ? "Can't play" : "Can't load the show"
            showRoot.isLoading = false
            showRoot.playOnLoad = false
            showRoot.waitingForOnDeck = false
            console.log("[ShowItem] Error: " + msg)
            if (waited)
                playFailed.tell(title, msg)
        }
    }

    // With nothing on deck: the first season with an episode not watched,
    // the numbered seasons before Specials (season 0, which the server
    // lists first); with all watched, the first numbered season.
    function startPlayFallback() {
        if (seasons.length === 0) {
            playFailed.tell("Can't play", "This show has no episodes")
            return
        }
        var unwatched = function(s) { return s.viewedLeafCount < s.leafCount }
        var numbered = function(s) { return (s.index || 0) > 0 }
        var pick = function(test) {
            for (var i = 0; i < seasons.length; i++) {
                if (test(seasons[i]))
                    return seasons[i]
            }
            return null
        }
        var targetSeason = pick(function(s) { return numbered(s) && unwatched(s) })
                           || pick(unwatched) || pick(numbered) || seasons[0]
        showRoot.playOnLoad = true
        plexBackend.load_children(targetSeason.ratingKey)
    }

    function playBestEpisodeFromList(epList) {
        var target = Episodes.best(epList, "viewCount")
        if (!target) {
            playFailed.tell("Can't play", "This season has no episodes")
            return
        }
        showRoot.navigateTo("Item.qml", { item: target, libraryName: libraryName }, {})
    }

    // The episode to play is being looked for (PLAY's Play Next Episode).
    readonly property bool findingEpisode: waitingForOnDeck || playOnLoad

    Component.onCompleted: {
        isLoading = true
        focusRow = 0
        if (item.ratingKey) {
            plexBackend.load_children(item.ratingKey)
            plexBackend.load_extras(item.ratingKey)
        }
    }

    focus: true

    // The season under the mouse becomes the cursor's (Main.qml's
    // followPointer()).
    function hoverRow(index) {
        seasonList.currentIndex = index
        focusRow = 2
    }

    Keys.onUpPressed: {
        if (focusRow === 2) {
            if (seasonList.currentIndex > 0) {
                seasonList.currentIndex--
            } else {
                focusRow = cardWriter.available ? 4 : (hasExtras ? 1 : 0)
            }
        } else if (focusRow === 4) {
            focusRow = hasExtras ? 1 : 0
        } else if (focusRow === 1) {
            focusRow = 0
        } else {
            if (seasons.length > 0) {
                seasonList.currentIndex = seasons.length - 1
                focusRow = 2
            } else if (cardWriter.available) {
                focusRow = 4
            } else if (hasExtras) {
                focusRow = 1
            }
        }
        seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
    }
    Keys.onDownPressed: {
        if (focusRow === 0) {
            if (hasExtras) focusRow = 1
            else if (cardWriter.available) focusRow = 4
            else if (seasons.length > 0) {
                seasonList.currentIndex = 0
                focusRow = 2
            }
        } else if (focusRow === 1) {
            if (cardWriter.available) focusRow = 4
            else if (seasons.length > 0) {
                seasonList.currentIndex = 0
                focusRow = 2
            } else {
                focusRow = 0
            }
        } else if (focusRow === 4) {
            if (seasons.length > 0) {
                seasonList.currentIndex = 0
                focusRow = 2
            } else {
                focusRow = 0
            }
        } else {
            if (seasonList.currentIndex < seasons.length - 1) {
                seasonList.currentIndex++
            } else {
                seasonList.currentIndex = 0
                focusRow = 0
            }
        }
        seasonList.positionViewAtIndex(seasonList.currentIndex, ListView.Contain)
    }
    Keys.onReturnPressed: {
        if (focusRow === 0) {
            if (seasons.length === 0 || findingEpisode) return
            playChoice.open()
        } else if (focusRow === 4) {
            cardWriter.open()
        } else if (focusRow === 1) {
            showRoot.navigateTo("Extras.qml", {
                extras: extras,
                ratingKey: item.ratingKey,
                itemTitle: item.title,
                libraryName: libraryName
            }, { focusRow: 1 })
        } else {
            var season = seasons[seasonList.currentIndex]
            if (!season) return
            showRoot.navigateTo("ItemSeason.qml", {
                item: season,
                showTitle: item.title,
                libraryName: libraryName
            }, { currentIndex: seasonList.currentIndex, focusRow: 2 })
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

            Column {
                width: root.sw * 0.1875 //120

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
                        // While PLAY looks for the episode.
                        text: showRoot.findingEpisode ? "WAIT\u2026"
                              : showRoot.resumeAvailable ? "RSUM \u25BA" : "PLAY \u25BA"
                        color: focusRow === 0 ? root.surfaceColor : root.primaryColor
                        font.family: root.globalFont
                        font.pixelSize: root.sh * 0.05 //24
                    }
                }

                // Extras Button
                Rectangle {
                    id: extrasButton
                    visible: showRoot.hasExtras
                    color: focusRow === 1 ? root.primaryColor : "transparent"
                    border.width: focusRow === 1 ? 0 : root.px
                    border.color: root.primaryColor
                    width: parent.width
                    height: extrasLabel.implicitHeight + root.sh * 0.025 //12
                    anchors.horizontalCenter: parent.horizontalCenter

                    Text {
                        id: extrasLabel
                        textFormat: Text.PlainText
                        text: "VIEW EXTRAS"
                        color: focusRow === 1 ? root.surfaceColor : root.primaryColor
                        font.family: root.globalFont
                        anchors.centerIn: parent
                        font.pixelSize: root.tinyText //12
                    }
                }

                // Write NFC Card. Directly under Extras so it collapses upward
                // when there are no extras, leaving screen height unchanged.
                Rectangle {
                    id: writeCardButton
                    visible: cardWriter.available
                    color: focusRow === 4 ? root.primaryColor : "transparent"
                    border.width: focusRow === 4 ? 0 : root.px
                    border.color: root.primaryColor
                    width: parent.width
                    height: writeCardLabel.implicitHeight + root.sh * 0.025 //12
                    anchors.horizontalCenter: parent.horizontalCenter

                    Text {
                        id: writeCardLabel
                        textFormat: Text.PlainText
                        text: "WRITE NFC CARD"
                        color: focusRow === 4 ? root.surfaceColor : root.primaryColor
                        font.family: root.globalFont
                        anchors.centerIn: parent
                        font.pixelSize: root.tinyText //12
                    }
                }
            }

            Column {
                topPadding: root.sh * 0.0083333 //4
                width: root.sw * 0.54375 //348
                spacing: root.sh * 0.0166667 //8

                //Name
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

                // Seasons & Year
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
                    text: item.summary || ""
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
            leftPadding: root.sw * 0.009375 //6;
            rightPadding: root.sw * 0.009375 //6;
            font.pixelSize: root.smallText //14
        }

        // Season List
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
                    on: seasonList.currentIndex === index && focusRow === 2
                    elides: false
                    text: modelData.title || ""
                    color: (seasonList.currentIndex === index && focusRow === 2)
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
                        visible: seasonList.currentIndex === index && focusRow === 2
                    }
                }
            }
        }
    }

    // Footer
    HintBar {
        id: footer
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE",
                             showRoot.findingEpisode ? "" : "select:SELECT"])
    }
    // PLAY prompt. Shuffle plays as a jukebox — endless random episodes drawn
    // from this show, reporting no timeline — so it must be a deliberate choice,
    // not something the play button silently does.
    ChoiceOverlay {
        id: playChoice
        anchors.fill: parent
        promptText:   "What would you like to play?"
        subtitleText: item.title || ""
        choices: [
            { label: showRoot.resumeAvailable ? "Resume Next Episode" : "Play Next Episode",
              action: "next" },
            { label: "Shuffle Episodes", action: "shuffle" }
        ]
        onClosed: showRoot.forceActiveFocus()
        onActivated: function(action) {
            if (action === "shuffle") {
                showRoot.navigateTo("QueuePlay.qml", {
                    shuffleScope: item.ratingKey,
                    title:        item.title,
                    libraryName:  libraryName
                }, { focusRow: 0 })
            } else {
                showRoot.waitingForOnDeck = true
                plexBackend.load_on_deck_for(item.ratingKey)
            }
        }
    }

    // What stood in the way of the page or of PLAY: the server's error, or
    // no episode to play.
    ChoiceOverlay {
        id: playFailed
        objectName: "playFailed"
        anchors.fill: parent
        z: 100
        promptKind: "notice"
        choices: [{ label: "OK", action: "ok" }]
        function tell(title, why) {
            promptText = title
            subtitleText = why
            open()
        }
        onClosed: showRoot.forceActiveFocus()
    }

    NfcCardWriter {
        id: cardWriter
        anchors.fill: parent
        offerShuffle: true
        cardRef:   item.guid || ""
        // Year included so two shows sharing a title stay distinct on disk.
        // Season and episode cards omit it — they are already unique by number.
        cardTitle: (item.title || "") + (item.year ? " (" + item.year + ")" : "")
        onClosed: showRoot.forceActiveFocus()
    }

}
