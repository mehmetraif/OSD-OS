import QtQuick

// A film's info, the way a deck's INFO key puts up what is on the tape: the
// PLAY box, its name, a line of facts and the story, then its details as
// menu lines (GENRE······DRAMA). It is the tree's last layer: a host opens it
// from a film (show(item)) and fills details as they come in. It covers its
// parent below the title bar, all of it where that is hidden.
//
// Select plays the film, up/down close it and move on through the list (the
// host moves its tree), and left or back close it. Right asks for the film's
// options (optionsRequested): its favourite, YouTube's Watch Later.
//
//     InfoPanel { anchors.fill: parent; onPlayRequested: (item) => … }
FocusScope {
    id: info

    // The entry shown; null while closed.
    property var item: null
    // { title, facts, summary, rows: [{ label, value }] }; until it is in,
    // the entry's own name and a "loading…" story.
    property var details: ({})
    property bool loading: false
    // The hint for right, a part of root.hintLine()'s; "" when the host
    // has no options.
    property string optionsHint: "browse:OPTIONS"

    signal playRequested(var item)
    signal optionsRequested(var item)
    signal moveRequested(int delta)
    signal closed()

    function show(entry) {
        item = entry
        details = ({})
        visible = true
        forceActiveFocus()
    }
    function close() {
        if (!visible) return
        visible = false
        item = null
        closed()
    }

    visible: false

    Keys.onPressed: function(event) {
        // Ctrl+Q and the rest go on to Main.qml.
        if (event.modifiers & Qt.ControlModifier)
            return
        event.accepted = true
        switch (event.key) {
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (!event.isAutoRepeat) info.playRequested(info.item)
            return
        case Qt.Key_Up:
            info.close()
            info.moveRequested(-1)
            return
        case Qt.Key_Down:
            info.close()
            info.moveRequested(1)
            return
        case Qt.Key_Right:
            if (info.optionsHint !== "" && !event.isAutoRepeat) info.optionsRequested(info.item)
            return
        case Qt.Key_Left:
        case Qt.Key_Space:
        case Qt.Key_Info:
        case Qt.Key_I:
            if (!event.isAutoRepeat) info.close()
            return
        }
        if (root.isBack(event) && !event.isAutoRepeat)
            info.close()
    }

    readonly property string title: details.title || (item ? (item.title || item.name || "") : "")
    readonly property string facts: details.facts || ""
    readonly property string summary: details.summary !== undefined && details.summary !== ""
                                       ? details.summary : (loading ? "loading…" : "")
    readonly property var rows: details.rows || []

    // Everything under the title bar, on the ground every view has (OSD
    // BACKGROUND): a window goes on under it as it was.
    OsdGround {
        y: root.barFoot //92
        width: parent.width
        height: parent.height - y
    }

    Row {
        id: top
        x: root.sw * 0.125 //80
        y: root.bodyTop //100
        spacing: root.sw * 0.0375 //24

        // PLAY, the way the deck's button reads when it is the one selected.
        Rectangle {
            width: root.sw * 0.1875 //120
            height: root.sh * 0.1166667 //56
            color: root.primaryColor
            antialiasing: false
            Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: "PLAY ►"
                color: root.surfaceColor
                font.family: root.globalFont
                font.pixelSize: root.sh * 0.05 //24
            }
        }

        Column {
            width: root.sw * 0.75 - root.sw * 0.1875 - top.spacing //336
            spacing: root.sh * 0.0166667 //8

            // The catalogue's words, as they are written.
            Text {
                width: parent.width
                textFormat: Text.PlainText
                text: info.title
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.sh * 0.05 //24
                elide: Text.ElideRight
            }

            Text {
                width: parent.width
                visible: text !== ""
                textFormat: Text.PlainText
                text: info.facts
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.noteText //16
                elide: Text.ElideRight
            }

            // The story, scrolling through when it is longer than its room.
            ScrolledLines {
                id: summaryBox
                width: parent.width
                // Longer by the title bar's room without it.
                height: root.sh * 0.4 - root.bodyTop //92
                text: info.summary
                color: root.primaryColor
                font.pixelSize: root.smallText //14
            }
        }
    }

    // The details, as menu lines.
    Column {
        x: root.sw * 0.125 //80
        y: top.y + top.height + root.sh * 0.0166667 //8
        width: root.sw * 0.75 //480
        Repeater {
            model: info.rows
            MenuRow {
                required property var modelData
                width: parent.width
                height: root.sh * 0.05 //24
                fontSize: root.sh * 0.0375 //18
                label: modelData.label
                value: modelData.value
            }
        }
    }

    HintBar {
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE", info.optionsHint, "select:PLAY"])
    }
}
