import QtQuick

// The footer every view carries: its hint line in the background colour on a
// solid bar across the screen's safe width, the way a deck's menu ends with
// "SELECT WITH (▲▼) AND (OK)". It is a Text, so a view sets its text and anchors
// exactly as on one; the bar keeps its own font size, a size a CRT reads, and
// steps it down only as far as a long hint line needs to fit the safe width.
// Settings' HINT BAR (root.hintBar) hides every one at once: by its opacity,
// so a view's own visible binding holds, and the window keeps its shape.
//
// In a monitor layout's frame (Settings → Look → Menu Layout, Main.qml's
// root.chrome) the frame writes the keys as the layout's guide, made from
// this line (or `guide`, a view's own lines for it): the bar tells it and
// draws nothing, keeping its room.
Text {
    id: hint
    textFormat: Text.PlainText

    // The key guide's lines in a monitor layout, where a view words them
    // itself (Settings'); else the frame makes them from the hint line.
    property var guide: []
    // Its part in a layout's frame, and whether the frame draws it.
    readonly property string frameRole: "hints"
    readonly property bool handed: root.monitorInk === true
    function tellFrame() {
        if (root.chrome)
            root.chrome.shown(hint, visible)
    }
    onVisibleChanged: tellFrame()
    Component.onCompleted: tellFrame()
    Component.onDestruction: if (root.chrome) root.chrome.shown(hint, false)

    // A bar with nothing to say (the start module's first view under Cabinet
    // Lock, with nothing to choose) isn't drawn: an empty strip says nothing.
    opacity: root.hintBar && !handed && text !== "" ? 1 : 0

    readonly property real largest: root.sh * 0.0375 //18
    readonly property real smallest: root.sh * 0.0291667 //14

    width: root.sw * 0.75 //480
    // Its place on every view, the gutter in from the bottom left; a view's
    // own anchors, where it gives some, win over these.
    x: root.sw * 0.125 //80
    y: parent ? parent.height - height - root.sh * 0.1041667 : 0 //50 above the foot
    color: root.surfaceColor
    font.family: root.globalFont
    font.pixelSize: Math.max(smallest, Math.min(largest,
        Math.floor(largest * (width - leftPadding - rightPadding) / Math.max(1, probe.advanceWidth))))
    elide: Text.ElideRight
    leftPadding: root.sw * 0.0125 //8
    rightPadding: root.sw * 0.0125 + statusRoom //8
    topPadding: root.px
    bottomPadding: root.px

    // The status icons, at the bar's right end while the title bar, whose they
    // are, is hidden (Settings' TITLE BAR): where the hint line leaves them
    // the room at its smallest size.
    readonly property real iconsWidth: statusLoader.item ? statusLoader.item.width + root.sw * 0.0125 : 0
    readonly property real statusRoom: iconsWidth > 0 && probe.advanceWidth * smallest / largest + iconsWidth
                                                         <= width - 2 * root.sw * 0.0125 ? iconsWidth : 0
    Loader {
        id: statusLoader
        active: !root.titleBar && root.statusIcons.length > 0
        opacity: hint.statusRoom > 0 ? 1 : 0
        anchors.right: parent.right
        anchors.rightMargin: root.sw * 0.0125 //8
        anchors.verticalCenter: parent.verticalCenter
        sourceComponent: StatusIcons { color: root.surfaceColor }
    }

    // The hint line's width at the largest size. TextMetrics rather than
    // FontMetrics.advanceWidth(), so the size follows the font once it is set.
    TextMetrics {
        id: probe
        font.family: root.globalFont
        font.pixelSize: hint.largest
        text: hint.text
    }

    // The bar, or the skin's picture of it (Settings → Look → Skin).
    SkinImage {
        id: skinnedBar
        z: -1
        anchors.fill: parent
        part: root.skin.hintBar
    }
    Rectangle {
        z: -1
        anchors.fill: parent
        visible: !skinnedBar.shown
        color: root.primaryColor
        antialiasing: false
    }
}
