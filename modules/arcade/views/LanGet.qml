import QtQuick
import Components
import "Rooms.js" as Rooms

// A game hosted on the local network that isn't in the games folder, or whose
// engine isn't here (navParams: room, its id in LAN Games), made ready to
// play (ArcadeBackend::getLanGame()): what there is to download and from
// whom, asked first; the engine installed, as its page in Settings does, back
// leaving it to go on by itself; then the game's files from its host's
// OSD/OS, how far they have come, back stopping them (what came is kept, and
// goes on from there the next time); the folder read again and the game
// checked; then the game joined, or watched where it is under way, as a
// listed one is (Play.qml, Root.qml's startGame()). What stands in the way
// (the host gone, no room on the disk, a set that doesn't play here) is said
// in its place, tried again where it still can be. Over the list, in
// the layout's frame (inFrame: Root.qml's coverInFrame), in the standard
// window (PromptScreen). The network is asked every 5 s while it is shown,
// as LAN Games is: a host that has stopped is said to be gone.
FocusScope {
    id: getRoot
    objectName: "lanGet"

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    // In the layout's frame (Main.qml), as Settings' pages are; and gone
    // once its game is joined, whose end is the list again (Root.qml).
    readonly property bool inFrame: true
    readonly property bool doneOnPlay: true

    focus: true

    readonly property int roomId: navParams.room !== undefined ? navParams.room : -1

    // How it stands (ArcadeBackend::lanGame()), read again as it changes and
    // as the rooms come. Its title, host and files kept as last said, for one
    // whose host has gone. Context properties read null while the module's
    // Loader tears this view down, hence the guards.
    property int revision: 0
    readonly property var now: (revision, arcadeBackend ? arcadeBackend.lanGame(roomId) : ({}))
    property var game: ({})
    readonly property string stage: now && now.state ? now.state : "gone"
    onNowChanged: keep()
    function keep() {
        if (now && now.title)
            game = now
    }
    readonly property string title: game.title || "The game"
    readonly property string engine: game.needs || ""
    readonly property bool hasFiles: !!game.files && game.files.length > 0
    readonly property string host: game.host || "Its host"

    property var progress: ({ received: 0, total: 0 })
    readonly property real part: progress.total > 0 ? Math.min(1, progress.received / progress.total) : 0

    // Asked for again after it couldn't be: "" until then.
    property string refused: ""
    function get() {
        progress = { received: 0, total: 0 }
        refused = arcadeBackend.getLanGame(roomId) ? "" : arcadeBackend.lastError()
        revision++
    }
    function join() {
        getRoot.navigateTo("Play.qml", { game: now.set, title: now.title,
                                         online: { room: roomId, host: now.host, lan: true, locked: !!now.password,
                                                   engine: now.engine || undefined, watch: !!now.watch } }, {})
    }
    // Back, from whatever it is at: a download under way stopped, and what
    // became of one forgotten.
    function leave() {
        if (arcadeBackend)
            arcadeBackend.stopLanGame()
        getRoot.goBack()
    }

    readonly property var choices: {
        switch (stage) {
        case "offered": return refused !== "" ? [{ label: "Try Again", action: "get" }, { label: "Back", action: "leave" }]
                                              : [{ label: "Download", action: "get" }, { label: "Not Now", action: "leave" }]
        case "ready": return [{ label: now.watch ? "Watch" : "Join", action: "join", starts: true },
                              { label: "Not Now", action: "leave" }]
        case "failed": return now.again ? [{ label: "Try Again", action: "get" }, { label: "Back", action: "leave" }]
                                        : [{ label: "Back", action: "leave" }]
        case "gone": return [{ label: "Back", action: "leave" }]
        }
        return []
    }
    // The first answer under the cursor as the question changes.
    property int choiceIndex: 0
    onStageChanged: {
        choiceIndex = 0
        progress = { received: 0, total: 0 }
    }
    onChoicesChanged: choiceIndex = Math.max(0, Math.min(choiceIndex, choices.length - 1))

    function choose(action) {
        if (action === "get")
            get()
        else if (action === "join")
            join()
        else
            leave()
    }

    Keys.onPressed: function(event) {
        if (event.modifiers & Qt.ControlModifier)
            return
        event.accepted = true
        if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            var count = choices.length
            if (count > 0)
                choiceIndex = (choiceIndex + (event.key === Qt.Key_Down ? 1 : count - 1)) % count
        } else if (event.isAutoRepeat) {
            return
        } else if (root.isBack(event)) {
            leave()
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            var choice = choices[choiceIndex]
            if (choice)
                choose(choice.action)
        }
    }

    Component.onCompleted: {
        keep()
        if (arcadeBackend)
            arcadeBackend.refreshLanRooms()
    }
    // The page gone another way (the module left): nothing goes on
    // downloading unseen.
    Component.onDestruction: if (arcadeBackend) arcadeBackend.stopLanGame()

    Timer {
        interval: 5000
        repeat: true
        running: getRoot.visible && !!arcadeBackend && !moduleRoot.away
        onTriggered: {
            if (getRoot.parent)
                arcadeBackend.refreshLanRooms()
        }
    }
    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        // A view let go by its Loader still hears these until it is deleted:
        // it reads nothing more.
        function onLanGameChanged() { if (getRoot.parent) getRoot.revision++ }
        function onLanRoomsChanged() { if (getRoot.parent) getRoot.revision++ }
        function onLanGameProgressChanged() { if (getRoot.parent) getRoot.progress = arcadeBackend.lanGameProgress() }
    }

    PromptScreen {
        id: screen
        kind: getRoot.stage === "failed" || getRoot.stage === "gone" || getRoot.refused !== "" ? "notice" : "question"
        title: getRoot.refused !== "" ? "Not Downloaded"
               : getRoot.stage === "offered" ? "Get This Game?"
               : getRoot.stage === "engine" || getRoot.stage === "getting" ? "Downloading"
               : getRoot.stage === "reading" ? "Checking the Game"
               : getRoot.stage === "ready" ? "Ready to Play"
               : getRoot.stage === "failed" ? "Not Downloaded" : "No Longer Hosted"
        message: getRoot.refused !== "" ? getRoot.refused
                 : getRoot.stage === "offered"
                   ? getRoot.title + (getRoot.hasFiles ? " isn't in your games folder: " + getRoot.host + " sends it"
                                                       : " plays in " + getRoot.engine + ", which isn't ready here")
                 : getRoot.stage === "engine" ? getRoot.engine + ", which " + getRoot.title + " plays in"
                 : getRoot.stage === "getting" ? getRoot.title + " from " + getRoot.host
                 : getRoot.stage === "reading" ? getRoot.title + "…"
                 : getRoot.stage === "ready" ? getRoot.title + " is ready here now"
                 : getRoot.stage === "failed" ? (getRoot.now.error || "It could not be downloaded")
                 : getRoot.host + " no longer hosts " + getRoot.title + " on this network"
        choices: getRoot.choices
        currentIndex: getRoot.choiceIndex
        onHovered: function(index) { getRoot.choiceIndex = index }
        hint: getRoot.stage === "getting" ? root.hintLine(["back:CANCEL"]) : ""

        // What there is to download, by name while it is asked, and how far
        // it has come.
        Column {
            id: what
            readonly property bool coming: getRoot.stage === "engine" || getRoot.stage === "getting"
            visible: getRoot.stage === "offered" && getRoot.refused === "" || coming
            width: screen.middleWidth
            spacing: root.sh * 0.0166667 //8

            Rectangle {
                visible: what.coming
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.round(parent.width * 0.75)
                height: root.sh * 0.0291667 //14
                color: "transparent"
                border.color: root.primaryColor
                border.width: root.px
                antialiasing: false
                Rectangle {
                    objectName: "lanGetBar"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.margins: 2 * root.px
                    width: Math.round((parent.width - 4 * root.px) * getRoot.part)
                    color: root.primaryColor
                    antialiasing: false
                }
            }
            Text {
                objectName: "lanGetFiles"
                width: parent.width
                textFormat: Text.PlainText
                text: getRoot.stage === "engine"
                      ? getRoot.now.waits || Math.round(getRoot.part * 100) + "%, " + getRoot.game.needsSize
                      : getRoot.stage === "getting"
                        ? Rooms.megabytes(getRoot.progress.received) + " of " + Rooms.megabytes(getRoot.game.size)
                        : Rooms.getSays({ files: getRoot.game.files, size: getRoot.game.size,
                                          engine: getRoot.engine, engineSize: getRoot.game.needsSize })
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: screen.mixedCase ? Font.MixedCase : Font.AllUppercase
                font.pixelSize: root.sh * 0.0375 //18
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }
        }
    }
}
