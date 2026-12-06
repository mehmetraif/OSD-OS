import QtQuick

// The help line under a settings menu: the focused line's description in an
// outlined box, on one line. A description too long for the box scrolls
// through it like a ticker, pausing whenever its start comes round again; one
// written as several lines reads as one, its lines joined with "•".
// Settings' HELP LINE (root.helpLine) hides every one at once, by its opacity,
// so a host's own visible binding holds and its menu keeps its shape; one
// whose lines are the page itself (ABOUT's) stays, with always.
//
// In a monitor layout's frame (Settings → Look → Menu Layout, Main.qml's
// root.chrome) the frame shows the line in its own place, with one of these
// of its own (ofFrame): a view's tells it its text and draws nothing.
Rectangle {
    id: help

    property string text: ""
    // The value now on the row, as the row shows it (the one being changed,
    // in a value's second step). A row's help is written "First sentence
    // [VALUE] what it does  [OTHER] what that does": with a value, the line
    // is the part before the first [ and the value's own [ ] alone, the
    // others' left out, and follows the value as ◄ ► change it. A key's
    // bracket ([ENTER], [►], as root.hints names them) says what the key
    // does and stays. With no value, or a text with no [ ], the text shows
    // whole.
    property string value: ""
    property bool always: false
    // The frame's own, which draws; a view's is handed to the frame.
    property bool ofFrame: false
    readonly property string frameRole: "help"
    readonly property bool handed: !ofFrame && root.monitorInk === true
    function tellFrame() {
        if (!ofFrame && root.chrome)
            root.chrome.shown(help, visible)
    }
    Component.onCompleted: tellFrame()
    Component.onDestruction: if (!ofFrame && root.chrome) root.chrome.shown(help, false)
    // Its text and outline: the scheme's colour, or a monitor layout's
    // (MonitorChrome), which may leave the box unframed.
    property color ink: root.primaryColor
    property bool framed: true
    readonly property bool shown: always || root.helpLine

    // A value's [ ] is its name as the row shows it, in any case: "Theme"
    // [THEME]; one shown with a note after it in ( ) is its name before them
    // or the note ("Theme (Glow)" [THEME], "USB Audio (Unplugged)"
    // [UNPLUGGED]).
    function cut(all, now) {
        var start = all.indexOf("[")
        if (now === "" || start < 0)
            return all
        var norm = function(s) { return String(s).toUpperCase().replace(/\s+/g, " ").trim() }
        var name = norm(now)
        var noted = name.match(/^(.*\S)\s*\(([^()]*)\)$/)
        var names = noted ? [name, noted[1], noted[2]] : [name]
        var hints = root.hints || {}
        var keys = Object.keys(hints).map(function(k) { return norm(hints[k]) })
        var kept = []
        var part = /\[([^\]]+)\]([^\[]*)/g
        var rest = all.substring(start)
        var m
        while ((m = part.exec(rest)) !== null) {
            var bracket = norm(m[1])
            if (names.indexOf(bracket) >= 0 || keys.indexOf("[" + bracket + "]") >= 0)
                kept.push("[" + m[1] + "] " + m[2].trim())
        }
        var head = all.substring(0, start).trim()
        return kept.length === 0 ? head : head === "" ? kept.join("  ") : head + "\n" + kept.join("  ")
    }
    readonly property string shownText: cut(text, value)
    readonly property string line: shownText.split("\n")
        .map(function(part) { return part.trim() })
        .filter(function(part) { return part !== "" })
        .join("  •  ")
    readonly property real pad: root.sw * 0.0125 //8
    // The gap between the end of the line and its start coming round again.
    readonly property real spacing: root.sw * 0.0625 //40
    readonly property real speed: root.sw * 0.09375 //60 px a second
    readonly property bool scrolls: first.implicitWidth > window.width
    // Under a ground laid over its view (a dialog's, the on-screen
    // keyboard's: Main.qml's underCover()): its ticker stands still there,
    // as hidden, and starts again as the ground goes.
    readonly property bool covered: scrolls && visible && root.underCover(help)
    // The ticker is going.
    readonly property alias ticking: ticker.running
    // How far the line has moved left, in whole pixels so it stays crisp.
    property real travel: 0

    width: root.sw * 0.75 //480
    height: root.menuRowHeight
    // Its place on every view, over the hint bar (Main.qml's helpLineMargin)
    // at the gutter's left; a view's own anchors, or the frame's place for
    // its own (x, y), win over these.
    x: root.sw * 0.125 //80
    y: parent ? parent.height - height - root.helpLineMargin : 0
    // Outlined rather than tinted: the OSD keeps to two colours.
    color: "transparent"
    border.width: framed ? root.px : 0
    border.color: ink
    antialiasing: false
    opacity: shown && !handed ? 1 : 0

    function restart() {
        ticker.stop()
        travel = 0
        if (scrolls && visible && shown && !handed && !covered)
            ticker.start()
    }
    // Deferred, so the text has its new width before it is measured.
    onLineChanged: Qt.callLater(restart)
    onVisibleChanged: {
        tellFrame()
        Qt.callLater(restart)
    }
    onShownChanged: Qt.callLater(restart)
    onHandedChanged: Qt.callLater(restart)
    onScrollsChanged: Qt.callLater(restart)
    onCoveredChanged: Qt.callLater(restart)

    Item {
        id: window
        anchors.fill: parent
        anchors.leftMargin: root.px + help.pad
        anchors.rightMargin: root.px + help.pad
        clip: true

        Row {
            x: help.scrolls ? -Math.round(help.travel) : Math.round((window.width - first.implicitWidth) / 2)
            anchors.verticalCenter: parent.verticalCenter
            spacing: help.spacing

            Text {
                id: first
                text: help.line
                // As it is: what a line quotes (a name, a file) isn't markup.
                textFormat: Text.PlainText
                color: help.ink
                font.family: root.globalFont
                font.pixelSize: root.sh * 0.0375 //18
            }
            // The start coming round again behind the end.
            Text {
                visible: help.scrolls
                text: help.line
                textFormat: Text.PlainText
                color: help.ink
                font.family: root.globalFont
                font.pixelSize: root.sh * 0.0375 //18
            }
        }
    }

    SequentialAnimation {
        id: ticker
        loops: Animation.Infinite
        PauseAnimation { duration: 1500 }
        NumberAnimation {
            target: help
            property: "travel"
            from: 0
            to: first.implicitWidth + help.spacing
            duration: 1000 * (first.implicitWidth + help.spacing) / help.speed
        }
    }
}
