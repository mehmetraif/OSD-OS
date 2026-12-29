import QtQuick

// Typing with a remote, the way a deck's menu spells a title: a grid of
// letters and digits under a line showing what has been typed. The arrows move
// the box, select types what is in it (or SPACE, DEL, OK on the last row), and
// back cancels. A real keyboard types straight in, which moves the box to OK
// so Enter then finishes. The mouse moves the box to the key under it, so a
// click types that key. Opened on text already there, the box starts on OK.
// A line longer than its box keeps its end in view. Backspace deletes a
// letter, and with none typed it is back too: a remote's back key may be it.
// It covers its parent below the title bar.
//     OnScreenKeyboard { anchors.fill: parent; onAccepted: (text) => … }
// For a password, a key or an address (caseSensitive), letters in both cases
// (SHIFT) and every sign on a keyboard, in two rows, the second of them
// changing with SHIFT: typed as they are and given back untrimmed. masked
// shows a star for each, and SHOW on the last row shows what was typed
// (HIDE hides it again). Inline, it lies in another view's window (the
// Arcade screen's Search, read as it is typed), which shows it and hands it
// the keys: only the line typed and the keys, across its own width, in
// letters of fontSize, the box and the cursor only while it has the keys
// (live). OK and back leave it to the view, OK taking nothing typed too
// (allowEmpty), and ◄ ► past the keys' ends go on to the view (pastEnd).
// For a code (alphabet: the only letters it takes, "23456789ABC…"), those
// letters alone, eight to a row, then DEL and OK: a letter typed on a
// keyboard in capitals, anything else (a dash, a space) left out; OK only
// once minLength are typed, the box going to it once maxLength are; and the
// line shown as format() gives it ("K7Q-M2X").
FocusScope {
    id: osk

    property string title: "Search"
    property string text: ""
    property int maxLength: 40
    property int minLength: 0
    property bool caseSensitive: false
    property bool masked: false
    // masked, shown as typed for now (SHOW).
    property bool revealed: false
    property bool shifted: false
    property bool inline: false
    // Typed on from a keyboard too: Right Shift is Shift here, not back
    // (InputManager reads it), which closed the keyboard and lost the line.
    readonly property bool typesShift: true
    property bool allowEmpty: false
    property string alphabet: ""
    // What the line shows of what is typed; as typed where unset.
    property var format: null

    signal accepted(string text)
    signal canceled()
    // Inline: ◄ (-1) or ► (1) pressed at the end of a row of keys.
    signal pastEnd(int direction)

    function open(initial) {
        text = alphabet !== "" ? taken(initial || "") : initial || ""
        shifted = false
        revealed = false
        // On text to edit, the box on OK, one select from keeping it; else on
        // the first letter.
        row = text !== "" ? rows.length - 1 : 0
        col = text !== "" ? okCol : 0
        visible = true
        forceActiveFocus()
    }
    // Hidden, it lets go of the keys too, so its view's own can have them.
    function close() {
        visible = false
        focus = false
    }

    readonly property var letters: [
        ["A", "B", "C", "D", "E", "F", "G", "H", "I", "J"],
        ["K", "L", "M", "N", "O", "P", "Q", "R", "S", "T"],
        ["U", "V", "W", "X", "Y", "Z", "0", "1", "2", "3"],
        ["4", "5", "6", "7", "8", "9", "-", "'", ".", "&"]
    ]
    // The signs: those of a password, then those of an address and the rest,
    // which SHIFT changes as it does the letters. / and : stay where they
    // are, the pairs (( ) [ ] and < > { }) under each other.
    readonly property var signs: ["@", "_", "!", "?", "#", "$", "%", "*", "+", "="]
    readonly property var moreSigns: shifted ? ["/", ":", "^", "`", "<", ">", "{", "}", "~", "|"]
                                             : ["/", ":", ",", ";", "(", ")", "[", "]", "\"", "\\"]
    // The grid's columns: a code's eight, every other keyboard's ten.
    readonly property int columns: alphabet !== "" ? 8 : 10
    readonly property var alphabetRows: {
        var made = []
        for (var i = 0; i < alphabet.length; i += columns)
            made.push(alphabet.slice(i, i + columns).split(""))
        return made
    }
    readonly property var rows: alphabet !== "" ? alphabetRows.concat([["DEL", "OK"]])
        : caseSensitive
        ? letters.map(function(keys) {
              return keys.map(function(key) { return shifted ? key : key.toLowerCase() })
          }).concat([signs, moreSigns,
                     masked ? ["SHIFT", "SPACE", "DEL", revealed ? "HIDE" : "SHOW", "OK"]
                            : ["SHIFT", "SPACE", "DEL", "OK"]])
        : letters.concat([["SPACE", "DEL", "OK"]])
    property int row: 0
    property int col: 0
    readonly property int okCol: rows[rows.length - 1].length - 1
    // What of a text a code's keys take: its letters of the alphabet, in
    // capitals, as many as fit.
    function taken(typed) {
        var made = ""
        var upper = String(typed).toUpperCase()
        for (var i = 0; i < upper.length && made.length < maxLength; i++) {
            if (alphabet.indexOf(upper.charAt(i)) >= 0)
                made += upper.charAt(i)
        }
        return made
    }
    // Whether OK takes what is typed.
    readonly property bool complete: alphabet !== "" ? text.length >= Math.max(1, minLength)
                                     : text.length >= minLength && (allowEmpty || text.trim() !== "")

    visible: false
    // The box on its key and the cursor after the line typed.
    readonly property bool live: !inline || activeFocus

    function press(key) {
        if (key === "OK") {
            if (!complete) return
            if (!inline)
                close()
            accepted(caseSensitive || alphabet !== "" ? text : text.trim())
        } else if (key === "DEL") {
            text = text.slice(0, -1)
        } else if (key === "SHIFT") {
            shifted = !shifted
        } else if (key === "SHOW" || key === "HIDE") {
            revealed = key === "SHOW"
        } else if (text.length < maxLength) {
            text += key === "SPACE" ? " " : key
            // A code typed whole: the box on OK, one select from taking it.
            if (alphabet !== "" && text.length === maxLength)
                moveTo(rows.length - 1, okCol)
        }
    }
    // What select does on the key in the box, for the hint bar.
    function selectHint() {
        var key = (rows[row] || [])[col] || ""
        if (key === "OK")
            return complete ? "select:OK" : ""
        if (key === "DEL")
            return "select:DELETE"
        if (key === "SHIFT" || key === "SHOW" || key === "HIDE")
            return "select:" + key
        return "select:TYPE"
    }
    // Down onto the last row's keys from the grid's column, and up from one
    // of them: three keys over the grid's ten columns, or four; a code's two
    // over its eight.
    function lastKeyOf(column) {
        var count = rows[rows.length - 1].length
        return count === 3 && columns === 10 ? Math.floor(column / 4) : Math.floor(column * count / columns)
    }
    function columnOf(key) {
        var count = rows[rows.length - 1].length
        return count === 3 && columns === 10 ? key * 4 : Math.round(key * columns / count)
    }
    // The box on row r, column c, within the row.
    function moveTo(r, c) {
        row = (r + rows.length) % rows.length
        col = Math.max(0, Math.min(rows[row].length - 1, c))
    }
    // A row up or down, round the ends, the column carried over: mapped onto
    // the last row's keys as the box comes down onto them, and back onto the
    // grid's columns as it leaves them.
    function step(delta) {
        var to = (row + delta + rows.length) % rows.length
        var last = rows.length - 1
        var c = col
        if (to === last && row !== last)
            c = lastKeyOf(c)
        else if (row === last && to !== last)
            c = columnOf(c)
        moveTo(to, c)
    }

    Keys.onPressed: function(event) {
        // Ctrl+Q and the rest go on to Main.qml. Ctrl with Alt is AltGr on
        // Windows (@, € and { on many layouts): typed as any other key.
        if ((event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.AltModifier))
            return
        event.accepted = true
        switch (event.key) {
        case Qt.Key_Up:    step(-1); return
        case Qt.Key_Down:  step(1); return
        // Inline, a key held stops at the row's end, and a press there goes on.
        case Qt.Key_Left:
            if (inline && col === 0) {
                if (!event.isAutoRepeat)
                    pastEnd(-1)
            } else {
                col = (col - 1 + rows[row].length) % rows[row].length
            }
            return
        case Qt.Key_Right:
            if (inline && col === rows[row].length - 1) {
                if (!event.isAutoRepeat)
                    pastEnd(1)
            } else {
                col = (col + 1) % rows[row].length
            }
            return
        case Qt.Key_Return:
        case Qt.Key_Enter: press(rows[row][col]); return
        case Qt.Key_Escape:
        case Qt.Key_Back: cancel(); return
        case Qt.Key_Backspace: backspace(event.isAutoRepeat); return
        case Qt.Key_Delete: press("DEL"); return
        }
        typeIn(event.text)
    }
    function cancel() {
        if (!inline)
            close()
        canceled()
    }
    // Backspace: with a letter to delete, it deletes it. With none typed it
    // is back, as in every view, or a remote whose back key is Backspace
    // would have no way out (OK takes nothing typed); not while held, so
    // that a line deleted by holding the key stays up.
    function backspace(held) {
        if (text !== "")
            press("DEL")
        else if (!held)
            cancel()
    }
    // Typed on a real keyboard: straight in, and the box goes to OK. Not a
    // control character (a Delete's U+007F). A code's keys take their own
    // letters alone, the box going to OK only once one is typed.
    function typeIn(typed) {
        if (alphabet !== "") {
            var letter = taken(typed)
            if (letter !== "" && text.length < maxLength) {
                text += letter
                moveTo(rows.length - 1, okCol)
            }
            return
        }
        var ch = caseSensitive ? typed : typed.toUpperCase()
        if (ch.length === 1 && ch >= " " && ch !== "\u007f" && text.length < maxLength) {
            text += ch
            row = rows.length - 1
            col = okCol
        }
    }

    // The mouse over a key (Hover.js, as Main.qml's pointer moves): the box
    // goes to it, so a click, which is select, types it.
    function hoverAt(x, y) {
        if (!live)
            return
        for (var r = 0; r < rows.length; r++) {
            for (var c = 0; c < rows[r].length; c++) {
                var key = keyItem(r, c)
                if (!key)
                    continue
                var p = key.mapFromItem(osk, x, y)
                if (p.x >= 0 && p.y >= 0 && p.x < key.width && p.y < key.height) {
                    moveTo(r, c)
                    return
                }
            }
        }
    }

    // The key drawn at row r, column c: none before the keyboard has shown.
    function keyItem(r, c) {
        return drawn.item ? drawn.item.keyAt(r, c) : null
    }

    property real fontSize: root.sh * 0.05 //24
    readonly property real cellW: inline ? Math.floor(width / columns) : Math.floor(root.sw * 0.75 / columns) //48
    readonly property real cellH: inline ? Math.round(fontSize * 1.4) : root.sh * 0.0666667 //32

    // What it draws, the line and the keys, is made as it first shows and
    // kept from then on: most views that carry a keyboard are left without
    // it ever opening.
    onVisibleChanged: if (visible) drawn.active = true
    Component.onCompleted: if (visible) drawn.active = true

    Loader {
        id: drawn
        anchors.fill: parent
        active: false
        sourceComponent: Item {
            function keyAt(r, c) {
                var line = keyRows.itemAt(r)
                return line ? line.keyAt(c) : null
            }

            // Everything under the title bar (or with none, the whole
            // screen), on the ground every view has (OSD BACKGROUND): a
            // window goes on under it as it was.
            OsdGround {
                visible: !osk.inline
                y: root.barFoot //92
                width: parent.width
                height: parent.height - y
            }

            Column {
                x: osk.inline ? 0 : root.sw * 0.125 //80
                y: osk.inline ? 0 : root.sh * 0.2083333 //100
                spacing: osk.inline ? Math.round(osk.fontSize * 0.4) : root.sh * 0.025 //12

                Text {
                    visible: !osk.inline
                    textFormat: Text.PlainText
                    text: osk.title
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: root.sh * 0.0375 //18
                }

                // What has been typed, with a block where the next letter goes.
                Rectangle {
                    width: osk.cellW * osk.columns
                    height: osk.cellH + 2 * root.px
                    color: "transparent"
                    border.width: root.px
                    border.color: root.primaryColor
                    antialiasing: false
                    clip: true
                    Row {
                        // From the box's left edge, until the line is longer than
                        // the box: then its end, where the next letter goes, stays
                        // in view, and its start runs out at the left.
                        readonly property real margin: root.sw * 0.0125 //8
                        x: Math.min(margin, parent.width - margin - typed.width - caret.width)
                        anchors.verticalCenter: parent.verticalCenter
                        Text {
                            id: typed
                            textFormat: Text.PlainText
                            text: osk.masked && !osk.revealed ? "*".repeat(osk.text.length)
                                  : osk.format ? osk.format(osk.text) : osk.text
                            color: root.primaryColor
                            font.family: root.globalFont
                            font.capitalization: osk.caseSensitive ? Font.MixedCase : Font.AllUppercase
                            font.pixelSize: osk.fontSize
                        }
                        Rectangle {
                            id: caret
                            width: Math.round(osk.fontSize * 0.55)
                            height: Math.round(osk.fontSize * 0.75)
                            anchors.verticalCenter: typed.verticalCenter
                            color: root.primaryColor
                            antialiasing: false
                            visible: blink.on && osk.live
                        }
                    }
                    Timer {
                        id: blink
                        property bool on: true
                        interval: 500
                        repeat: true
                        running: osk.visible && osk.live
                        onTriggered: on = !on
                    }
                }

                Column {
                    Repeater {
                        id: keyRows
                        model: osk.rows.length
                        Row {
                            id: keyRow
                            required property int index
                            readonly property var keys: osk.rows[index]
                            // The last row's keys share the grid's width; a
                            // row of the grid short of its columns (a code's
                            // last letters) keeps their places.
                            readonly property real keyW: index < osk.rows.length - 1 || keys.length === osk.columns
                                                         ? osk.cellW : osk.cellW * osk.columns / keys.length
                            function keyAt(c) { return keyRepeater.itemAt(c) }
                            // A key for each place in the row, made once: SHIFT (and
                            // SHOW) change what the keys say, not the keys, which
                            // would otherwise all be made again at each press.
                            Repeater {
                                id: keyRepeater
                                model: keyRow.keys.length
                                Item {
                                    required property int index
                                    readonly property string label: keyRow.keys[index] || ""
                                    readonly property bool current: osk.row === keyRow.index && osk.col === index
                                    width: keyRow.keyW
                                    height: osk.cellH
                                    SelectionBox {
                                        anchors.centerIn: parent
                                        width: keyText.implicitWidth + 2 * root.sw * 0.009375
                                        height: parent.height
                                        visible: parent.current && osk.live
                                        skinned: false
                                    }
                                    Text {
                                        id: keyText
                                        anchors.centerIn: parent
                                        textFormat: Text.PlainText
                                        text: parent.label
                                        color: parent.current && osk.live ? root.surfaceColor : root.primaryColor
                                        font.family: root.globalFont
                                        font.pixelSize: osk.fontSize
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // All four arrows move the box; select's word is what it does
            // on the key in it (nothing on OK with nothing typed).
            HintBar {
                visible: !osk.inline
                text: root.hintLine(["back:CANCEL", "arrows:MOVE", osk.selectHint()])
            }
        }
    }
}
