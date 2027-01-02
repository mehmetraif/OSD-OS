import QtQuick
import Components

FocusScope {
    id: itemsRoot
    // In the layout's frame (Main.qml): what it says in the middle of the
    // pane, beside the column a layout keeps on the screen.
    readonly property bool inFrame: true

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    focus: true

    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            goBack()
            event.accepted = true
        }
    }

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
    }

    Item {
        anchors.top: parent.top
        anchors.left: parent.left
        // In the middle of what the title bar leaves, or of its room too.
        anchors.topMargin: root.sh * 0.2604167 - root.titleRoom / 2 //125
        // The pane's, in a layout's frame (Main.qml's): down to its foot in
        // a monitor layout's.
        anchors.leftMargin: root.paneX //74
        width: root.paneWidth //492
        height: root.monitorFramed === true ? Math.min(root.sh * 0.525, root.paneBottom - y) : root.sh * 0.525 //252

        Item {
            anchors.centerIn: parent
            height: statusIndicator.height

            Item {
                id: statusIndicator
                anchors.horizontalCenter: parent.horizontalCenter
                width: statusIndicatorImage.width
                height: root.sh * 0.3791667 //182
                // In the scheme's colour through the app's icon provider, as
                // the title bar's icon is (AppBar).
                Image {
                    id: statusIndicatorImage
                    height: parent.height
                    sourceSize.height: height
                    source: root.iconUrl(root.primaryColor, Qt.resolvedUrl("../assets/images/vhs.svg"))
                }
                // No reader, or a card it doesn't know: the icon is dithered,
                // the two-colour stand-in for a faded one.
                Dither {
                    anchors.fill: statusIndicatorImage
                    visible: !nfcReaderBackend.readerConnected || nfcReaderBackend.cardState === "unmatched"
                }
            }

            Rectangle {
                id: statusLabel
                anchors.centerIn: parent
                color: root.surfaceColor
                width: statusIndicatorImage.width * 0.365
                height: statusIndicator.height * 0.375
                clip: true
                Text {
                    id: statusText
                    textFormat: Text.PlainText
                    text: !nfcReaderBackend.readerConnected
                            ? (nfcReaderBackend.readerProblem ? "No access to the reader" : "Reader not connected")
                        : nfcReaderBackend.cardState === "matched" ? "Playing \u25BA"
                        : nfcReaderBackend.cardState === "unmatched" ? "Card not matched"
                        : "Tap a card to play"
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    width: parent.width * 0.9
                    height: parent.height * 0.9
                    anchors.centerIn: parent
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                    font.pixelSize: root.noteText //16
                    wrapMode: Text.WordWrap
                    lineHeight: 1.3
                }
            }

            Text {
                id: additionalText
                textFormat: Text.PlainText
                // Naming the reader matters because there is no reader picker —
                // detection is automatic, so this line is how you tell which
                // driver won, and what to plug in when nothing was found. A
                // reader found that the user has no permission on says so, and
                // what gives it (readerProblem): it would otherwise look as if
                // none were plugged in.
                text: !nfcReaderBackend.readerConnected
                        ? (nfcReaderBackend.readerProblem ? nfcReaderBackend.readerProblem
                           : nfcReaderBackend.pcscAvailable ? "Connect a PN532 USB or PC/SC reader"
                                                            : "Connect a PN532 USB reader")
                    : nfcReaderBackend.cardState === "matched" ? nfcReaderBackend.videoTitle
                    : nfcReaderBackend.cardState === "unmatched" ? nfcReaderBackend.cardUid
                    : nfcReaderBackend.readerName
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                // Kept on the screen: a long title or device path is cut in
                // the middle rather than run off both sides.
                width: Math.min(implicitWidth, root.sw * 0.94)
                elide: Text.ElideMiddle
                horizontalAlignment: Text.AlignHCenter
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.bottom: parent.bottom
                anchors.bottomMargin: root.sh * 0.05 //24
                font.pixelSize: root.smallText //14
            }
        }
    }

    // Dwell on the matched-cassette state (PLAYING ► + title) briefly before
    // handing off to the player, so a tap gets on-screen confirmation of what
    // matched instead of a hard cut to the loading screen. Extra taps during
    // the dwell are already ignored by the backend (m_playbackActive), and
    // backing out mid-dwell is safe: leaving the module disarms the backend.
    Timer {
        id: matchedDwell
        interval: 1200
        repeat: false
        property string pendingPath: ""
        property string pendingTitle: ""
        // Set for a handoff card; empty for an ordinary file/stream card.
        property string pendingModule: ""
        property string pendingRef: ""
        property string pendingMode: ""
        onTriggered: {
            if (pendingModule !== "") {
                // Leaves this module entirely: the shell pushes the NFC module as
                // the back target, so ending playback returns to the tap screen.
                var entry = appCore.module_entry_point(pendingModule)
                if (entry === "") return
                moduleRoot.navigateTo(entry, {
                    cardRef:   pendingRef,
                    cardMode:  pendingMode,
                    cardTitle: pendingTitle
                }, {})
                return
            }
            navigateTo("Player.qml", { videoPath: pendingPath, title: pendingTitle }, {})
        }
    }

    Connections {
        target: nfcReaderBackend
        // A matched card tap hands off to Player.qml, which owns the whole mpv
        // session (launch, key forwarding over IPC, exit handling).
        function onPlaybackRequested(videoPath) {
            matchedDwell.pendingModule = ""
            matchedDwell.pendingPath = videoPath
            matchedDwell.pendingTitle = nfcReaderBackend.videoTitle
            matchedDwell.restart()
        }
        // A card pointing at another module's content (e.g. a Plex guid). Same
        // dwell-then-hand-off shape; that module owns resolution and playback.
        function onCardHandoffRequested(moduleId, ref, mode) {
            matchedDwell.pendingModule = moduleId
            matchedDwell.pendingRef   = ref
            matchedDwell.pendingMode  = mode
            matchedDwell.pendingPath  = ""
            matchedDwell.pendingTitle = nfcReaderBackend.videoTitle
            matchedDwell.restart()
        }
    }

    HintBar {
        id: footer
        text: root.hints.back + ":BACK"
    }
}