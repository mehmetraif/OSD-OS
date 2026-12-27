import QtQuick
import Components
import "Rooms.js" as Rooms

// A recomp engine's room's page (CPS-2 Recomp's, SF3comp's, Spelunkomp's):
// a match its own service's lobby lists, from Online Games, or a game
// another OSD/OS hosts and announces on the local network, from LAN Games
// (navParams: room, its id; lan), as ArcadeBackend::recompRoom() has it.
// Each of what is said of it on a line of its own (Rooms.recompLines(): its
// game and file, its engine by name, its code or its host's address and
// port, who hosts it, its version against yours, its players, whether it is
// under way, how long ago it was hosted, how it is reached, and whether it
// can be joined, why not), with Join first for one that can be joined, or
// Watch for one under way whose host lets viewers in, which plays it as
// Online Games and LAN Games do; or Download for a game that isn't in the
// folder and its host sends, or whose engine isn't here (LanGet.qml). Read
// again while the page is shown, every 20 s from the lobby and every 5 s from
// the network, as the lists are; a room gone from there is kept as it was,
// with nothing to join. Back goes back to where the page was opened from.
FocusScope {
    id: recompRoot

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    focus: true

    readonly property int roomId: navParams.room !== undefined ? navParams.room : -1
    readonly property bool lan: !!navParams.lan

    // Read again as the rooms come. Context properties read null while the
    // module's Loader tears this view down, hence the guards.
    property int revision: 0
    readonly property var now: (revision, arcadeBackend ? arcadeBackend.recompRoom(roomId, lan) : ({}))
    // The room as last listed: kept, with nothing to join, once it is gone.
    property var room: ({})
    // The line the cursor was on as the room was read again, until it is put
    // back there (keepLine()).
    property var heldLine: null
    onNowChanged: {
        // The cursor on the line it was on, which the new lines take back to
        // the first (Join): a minute on, How Long Ago differs. The line as it
        // was before the first of the changes before keepLine() comes. Not
        // once the Loader has let the view go.
        var on = roomLines.currentIndex
        var label = (lines[on] || {}).label
        if (!heldLine && recompRoot.parent && label !== undefined) {
            heldLine = { label: label, at: on }
            Qt.callLater(keepLine)
        }
        if (now && now.kind === "recomp") {
            room = now
        } else if (room.kind === "recomp" && (room.joinable || room.get)) {
            room = Object.assign({}, room, {
                joinable: false,
                get: undefined,
                why: lan ? "It is no longer hosted on this network" : "It is no longer in " + room.core + "'s lobby"
            })
        }
    }
    readonly property var lines: room.kind === "recomp" ? Rooms.recompLines(room) : []

    // The cursor on the line it was on (heldLine), by its label, else at
    // the same place, or on the last. Deferred (Qt.callLater), it may come
    // once the view is let go.
    function keepLine() {
        var held = heldLine
        heldLine = null
        if (!held || !recompRoot.parent)
            return
        var i = 0
        while (i < lines.length && lines[i].label !== held.label)
            ++i
        roomLines.currentIndex = i < lines.length ? i : Math.max(0, Math.min(held.at, lines.length - 1))
        roomLines.show(roomLines.currentIndex)
    }

    function join() {
        if (room.get) {
            recompRoot.navigateTo("LanGet.qml", { room: roomId, backTo: { path: "RecompRoom.qml", params: navParams } }, {})
            return
        }
        if (!room.joinable)
            return
        recompRoot.navigateTo("Play.qml", { game: room.set, title: room.title,
                                            online: { room: roomId, host: room.host, lan: lan, engine: room.engine,
                                                      watch: Rooms.watched(room) } },
                              {})
    }

    Component.onCompleted: {
        if (now && now.kind === "recomp")
            room = now
        if (!arcadeBackend)
            return
        if (lan)
            arcadeBackend.refreshLanRooms()
        else
            arcadeBackend.refreshRooms()
    }

    // As the lists are asked again while they are shown: not under the
    // screen saver, nor behind a game's screen.
    Timer {
        interval: recompRoot.lan ? 5000 : 20000
        repeat: true
        running: recompRoot.visible && !!arcadeBackend && !moduleRoot.away
        onTriggered: {
            if (!recompRoot.parent)
                return
            if (recompRoot.lan)
                arcadeBackend.refreshLanRooms()
            else
                arcadeBackend.refreshRooms()
        }
    }
    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        // A view let go by its Loader still hears the rooms until it is
        // deleted: it reads nothing more.
        function onRoomsChanged() {
            if (recompRoot.parent && !recompRoot.lan)
                recompRoot.revision++
        }
        function onLanRoomsChanged() {
            if (recompRoot.parent && recompRoot.lan)
                recompRoot.revision++
        }
    }

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: recompRoot.room.title || ""
    }

    Text {
        x: root.sw * 0.125 //80
        y: root.sh * 0.2041667 //98
        width: root.sw * 0.75 //480
        text: recompRoot.room.kind === "recomp" ? recompRoot.room.core + " • Hosted by " + recompRoot.room.host
              : recompRoot.lan ? "No longer hosted on this network" : "No longer in its lobby"
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: root.primaryColor
        font.family: root.globalFont
        font.capitalization: Font.AllUppercase
        font.pixelSize: root.sh * 0.0375 //18
    }

    MenuList {
        id: roomLines
        objectName: "roomLines"
        focus: true
        model: recompRoot.lines
        // Under the line above, down to where every view's list ends over a
        // help line, which this page always has.
        anchors.topMargin: root.sh * 0.2833333 //136
        height: root.sh * 0.4333333 + root.hintRoom //208

        delegate: MenuRow {
            required property var modelData
            required property int index
            width: roomLines.width
            height: root.menuRowHeight
            label: modelData.label
            value: modelData.value || ""
            icons: modelData.type === "join" ? ["play"] : modelData.type === "get" ? ["down"] : modelData.icons || []
            keepValue: true
            selected: roomLines.currentIndex === index
        }

        Keys.onPressed: function(event) {
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                if (!event.isAutoRepeat && (recompRoot.lines[currentIndex] || {}).type)
                    recompRoot.join()
                event.accepted = true
            } else if (root.isBack(event)) {
                if (!event.isAutoRepeat)
                    recompRoot.goBack()
                event.accepted = true
            }
        }
    }

    // What is said of the line, and why it can't be joined: there with Help
    // Line off too, as on the RetroArch Lobby's room page.
    HelpLine {
        always: true
        text: (recompRoot.lines[roomLines.currentIndex] || {}).description || ""
    }

    HintBar {
        readonly property var line: recompRoot.lines[roomLines.currentIndex] || {}
        text: root.hintLine(["back:BACK", recompRoot.lines.length > 1 ? "navigate:NAVIGATE" : "",
                             line.type ? "select:" + line.label.toUpperCase() : ""])
    }
}
