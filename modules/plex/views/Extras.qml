import QtQuick
import Components
import "PlexPlay.js" as PlexPlay

FocusScope {
    id: extrasRoot
    // A list, though in no layout's frame: it goes without its title bar
    // with Settings' Title Bar off (Main.qml's titleBar).
    readonly property bool titleless: true

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    // Extras arrive fully-formed via navParams (fetched by the detail view that
    // pushed us), so there is no loading state — each entry is a playable
    // detail (buildItemDetail shape) plus extraTypeLabel. They are re-fetched
    // on load anyway (see Component.onCompleted): the navParams copy is a
    // snapshot whose viewOffsets go stale once an extra is partially played.
    property var extras: navParams.extras || []
    property string itemTitle: navParams.itemTitle || ""
    property string libraryName: navParams.libraryName || ""

    // The extra whose stream is being prepared; set on ENTER, cleared on error.
    // Doubles as the launch guard so stray streamUrlReady signals are ignored.
    property var launchingExtra: null

    // Fresh session per play so Plex builds a new transcode for each launch
    // instead of reusing the prior one (mirrors Item.qml).
    property string sessionId: ""

    Connections {
        target: plexBackend

        function onExtrasLoaded(items) {
            // Fresh viewOffsets so replaying a partially-watched extra can
            // resume. Ignore empty results — a transient fetch failure must
            // not blank a list we already have.
            if (!items || items.length === 0) return
            var idx = itemList.currentIndex
            extrasRoot.extras = items
            itemList.currentIndex = Math.min(Math.max(idx, 0), items.length - 1)
            itemList.positionViewAtIndex(itemList.currentIndex, ListView.Contain)
        }

        function onStreamUrlReady(url, plexToken) {
            var d = extrasRoot.launchingExtra
            if (!d) return

            // The server's selections, as CardPlay and QueuePlay pass them:
            // the Player finds their tracks (initStreamIndices).
            extrasRoot.navigateTo("Player.qml",
                                  PlexPlay.playerParams(d, url, plexToken, extrasRoot.sessionId, { allowAutoplay: false }),
                                  { currentIndex: itemList.currentIndex })
        }

        function onErrorOccurred(msg) {
            // The stream an extra's PLAY asked for won't come: the list has
            // the keys again with nothing on the screen to say why, so the
            // log does: the extra, and the server's words.
            var d = extrasRoot.launchingExtra
            if (d)
                mpvController.logFailure("Extras", "\"" + (d.title || "") + "\" (" + d.ratingKey + ")", msg)
            else
                console.log("[Extras] Error: " + msg)
            extrasRoot.launchingExtra = null
        }
    }

    Component.onCompleted: {
        if (extras.length > 0) {
            var st = navParams.navListState || {}
            itemList.currentIndex = Math.min(st.currentIndex ?? 0, extras.length - 1)
            itemList.positionViewAtIndex(itemList.currentIndex, ListView.Contain)
        }
        if (navParams.ratingKey) plexBackend.load_extras(navParams.ratingKey)
    }

    focus: true

    Keys.onUpPressed: {
        if (launchingExtra || extras.length === 0) return
        if (itemList.currentIndex > 0) itemList.currentIndex--
        else itemList.currentIndex = extras.length - 1
        itemList.positionViewAtIndex(itemList.currentIndex, ListView.Contain)
    }
    Keys.onDownPressed: {
        if (launchingExtra || extras.length === 0) return
        if (itemList.currentIndex < extras.length - 1) itemList.currentIndex++
        else itemList.currentIndex = 0
        itemList.positionViewAtIndex(itemList.currentIndex, ListView.Contain)
    }
    Keys.onReturnPressed: {
        if (launchingExtra) return
        var d = extras[itemList.currentIndex]
        if (!d) return
        launchingExtra = d
        sessionId = plexBackend.new_session_id()
        // No track persistence here: extras play with the server's default
        // audio/subtitle selection (there is no track UI on this screen).
        plexBackend.start_stream(d, sessionId, d.selectedAudioId || "", d.selectedSubtitleId || "0")
    }
    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            // A transcode still on its way is dropped as it comes, not played
            // in the detail screen back is going to.
            if (launchingExtra)
                plexBackend.cancel_stream()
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
        subtitle: itemTitle
    }

    // List
    ListView {
        id: itemList
        model: extras
        anchors.top: parent.top
        anchors.left: parent.left
        // The pane, where every view has its list (the page is in no frame).
        anchors.topMargin: root.listY
        anchors.leftMargin: root.paneX
        width: root.paneWidth
        // A row more for each bar that is off.
        height: root.sh * 0.525 + (root.titleBar ? 0 : root.sh * 0.075) + (root.hintBar ? 0 : root.sh * 0.075)
        clip: true
        focus: true

        delegate: Item {
            width: itemList.width
            height: root.sh * 0.075 //36

            // Full-width background highlight for the active row
            Rectangle {
                color: root.cursorColor
                anchors.fill: parent
                visible: itemList.currentIndex === index
            }

            // Vertical stack for Type and Title
            Column {
                id: textColumn
                anchors.left: parent.left
                anchors.leftMargin: root.sw * 0.0109375 //7
                anchors.verticalCenter: parent.verticalCenter
                spacing: root.sh * 0.0041667 //2

                Text {
                    id: extraType
                    textFormat: Text.PlainText
                    text: modelData.extraTypeLabel || ""
                    color: itemList.currentIndex === index ? root.cursorInk : root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: root.tinyText //12
                }

                // Clipped title with marquee scroll when it overflows the row
                ScrolledText {
                    id: extraTitleClip
                    width: Math.min(implicitWidth, itemList.width - root.sw * 0.021875) //14
                    on: itemList.currentIndex === index
                    elides: false
                    text: modelData.title || ""
                    color: itemList.currentIndex === index ? root.cursorInk : root.primaryColor
                    font.pixelSize: root.noteText //16
                }
            }
        }
    }

    // Footer
    HintBar {
        id: footer
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE", "select:SELECT"])
    }

    // Launch overlay — covers the list while Plex prepares the stream so a
    // slow server doesn't make the app look frozen after pressing SELECT.
    // The loading screen draws its own ground.
    Item {
        anchors.fill: parent
        visible: launchingExtra !== null
        z: 100

        LoadingScreen {
            anchors.fill: parent
            source: moduleRoot.moduleName
            // Where it is and how long it is, as the server says.
            startMs: launchingExtra ? (launchingExtra.viewOffset || 0) : 0
            durationMs: launchingExtra ? (launchingExtra.duration || 0) : 0
        }

        HintBar {
            text: root.hints.back + ":CANCEL"
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: root.sh * 0.1041667 //50
        }
    }
}
