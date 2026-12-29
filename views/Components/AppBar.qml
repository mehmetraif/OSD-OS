import QtQuick

// The title bar every view starts with, the way a deck's on-screen menu does:
// the module's logo, then a solid bar with its name and where you are in it in
// the background colour, and at its right end the status icons (Settings →
// Look → Status Icons). The logo is in the bar's colour, a fifth taller than the bar
// so it stands out of it above and below, with an art pixel of space either
// side of it.
//
// In a monitor layout's frame (Settings → Look → Menu Layout, Main.qml's
// root.chrome) the frame writes the title in its own place, the layout's
// way: the bar tells it what it holds and draws nothing, keeping its room.
//
// Settings' TITLE BAR (Main.qml's root.titleBar) hides those of the menus and
// lists: by its opacity, as the hint bar is hidden, so a view's own visible
// binding holds. Their rows take its room (root.titleRoom), and its status
// icons go to the hint bar's right end (HintBar).
Item {
    id: appBar

    property url iconSource: "../../assets/images/logo.svg"
    property string title: "OSD/OS"
    property string subtitle: ""
    // A note at the bar's right end, before the status icons: Settings'
    // address on the network. It has the room the title and the subtitle
    // leave whole, and scrolls through when it is longer (noteClip).
    property string note: ""
    // Where the view is, from the top level down to it, for a layout that
    // writes the way (Flat Panel's ">Settings >Network >Wi-Fi"): the steps
    // the view adds to the way to it, which the frame keeps. Unless set, the
    // title and then the subtitle's parts ("Look / Effects"). A view whose
    // subtitle is no step of the way (an address, a version) sets its own.
    property var path: null
    // What a monitor layout's frame writes in the title's place as it is,
    // in place of the way: a question, the main menu's name.
    property string frameTitle: ""
    // Its part in a layout's frame, and whether the frame draws it.
    readonly property string frameRole: "title"
    readonly property bool handed: root.monitorInk === true
    function tellFrame() {
        if (root.chrome)
            root.chrome.shown(appBar, visible)
    }
    onVisibleChanged: tellFrame()
    Component.onCompleted: tellFrame()
    Component.onDestruction: if (root.chrome) root.chrome.shown(appBar, false)
    readonly property bool shown: root.titleBar && !handed
    opacity: shown ? 1 : 0

    readonly property bool hasLogo: iconSource.toString() !== "" && logo.status === Image.Ready
    // No room for the subtitle beside a title that fills the bar.
    readonly property bool subtitleShown: subtitle !== "" && !titleClip.clip
                                          && titleClip.width + 2 * content.spacing + root.px < content.width
    // What the title and its subtitle take whole, before the note.
    readonly property real headWidth: titleClip.implicitWidth
                                      + (subtitle !== "" ? 2 * content.spacing + root.px + subtitleText.implicitWidth : 0)
    // A fifth taller than the bar, in whole art pixels.
    readonly property real logoHeight: Math.round(height * 1.2 / root.px) * root.px

    // Fits the standard screen gutter — 80px (root.sw * 0.125) on each side.
    // The subtitle elides when it would overflow this width; a title too
    // long for it scrolls.
    width: root.sw * 0.75 //480
    height: content.height + 2 * root.px
    // Its place on every view, the gutter in from the top left; a view's
    // own anchors, where it gives some, win over these.
    x: root.sw * 0.125 //80
    y: root.sh * 0.125 //60

    // The logo's own ground, the background colour: through the gaps in its
    // drawing, a video playing behind the menus would show otherwise.
    Rectangle {
        visible: appBar.hasLogo
        x: logo.x
        y: logo.y
        width: logo.width
        height: logo.height
        color: root.surfaceColor
        antialiasing: false
    }

    Image {
        id: logo
        visible: appBar.hasLogo
        x: root.px
        y: Math.round((appBar.height - height) / 2)
        height: appBar.logoHeight
        width: implicitWidth
        sourceSize.height: appBar.logoHeight
        // Drawn by OsdIconProvider in the bar's colour, from the original at
        // this height, or from the skin's icon of its name (Settings → Look → Skin).
        // Resolved here, so a path relative to this file works as it always
        // has.
        source: appBar.iconSource.toString() !== "" && appBar.logoHeight > 0
                ? root.iconUrl(root.primaryColor, root.skinIcon(Qt.resolvedUrl(appBar.iconSource)))
                : ""
    }

    Rectangle {
        id: bar
        x: appBar.hasLogo ? logo.x + logo.width + root.px : 0
        width: appBar.width - x
        height: appBar.height
        // The skin's picture of the bar, when it has one (Settings → Look → Skin).
        color: skinnedBar.shown ? "transparent" : root.primaryColor
        antialiasing: false

        SkinImage {
            id: skinnedBar
            anchors.fill: parent
            part: root.skin.titleBar
        }
        // How far from the bar's right end what is written on it stops: the
        // gutter the title has at its left, or clear of the skin's drawing
        // at that end (its picture's right border), where that is wider.
        readonly property real endMargin: Math.max(content.x, skinnedBar.shown ? skinnedBar.side(2) * root.px : 0)

        // What is on, at the bar's right end, in the title's colour, and the
        // note before it.
        StatusIcons {
            id: statusRow
            anchors.right: parent.right
            anchors.rightMargin: bar.endMargin
            anchors.verticalCenter: parent.verticalCenter
            color: root.surfaceColor
        }
        // The note in the room the title and the subtitle leave it, cut on
        // the font's character grid, scrolled through when it is longer,
        // as the title is; none where there is no room for a few of its
        // letters. Still under the screen saver, or while the monitor
        // layout's frame writes the bar.
        ScrolledText {
            id: noteClip
            readonly property real cell: Math.max(1, noteCell.advanceWidth)
            readonly property real room: bar.width - content.x - bar.endMargin
                                         - (statusRow.visible ? statusRow.width + content.spacing : 0)
                                         - appBar.headWidth - content.spacing
            visible: appBar.note !== "" && room >= 4 * cell
            width: Math.max(0, Math.min(implicitWidth, Math.floor(room / cell) * cell))
            anchors.right: statusRow.visible ? statusRow.left : parent.right
            anchors.rightMargin: statusRow.visible ? content.spacing : bar.endMargin
            anchors.verticalCenter: parent.verticalCenter
            on: true
            resting: !appBar.shown || root.screenSaverActive === true
            text: appBar.note
            color: root.surfaceColor
            font.pixelSize: root.smallText //14

            TextMetrics {
                id: noteCell
                font: noteClip.font
                text: "M"
            }
        }

        Row {
            id: content
            x: root.sw * 0.0125 //8
            // The bar but for the note and the status icons, a spacing short
            // of them.
            width: bar.width - x - bar.endMargin - (statusRow.visible ? statusRow.width + spacing : 0)
                   - (noteClip.visible ? noteClip.width + spacing : 0)
            // A line of title text, subtitle or not.
            height: Math.max(implicitHeight, root.sh * 0.05) //24
            anchors.verticalCenter: parent.verticalCenter
            spacing: root.sw * 0.025 //16

            // The title, scrolled through when it is too long for the bar (a
            // question naming a long display output, say), as a row's value is
            // while it is selected (MenuRow). Cut on the font's character
            // grid, as a row's value is.
            ScrolledText {
                id: titleClip
                readonly property real cell: Math.max(1, titleCell.advanceWidth)
                width: Math.min(implicitWidth, Math.floor(content.width / cell) * cell)
                anchors.verticalCenter: parent.verticalCenter
                clip: implicitWidth > width
                // Whole, and still while it is hidden or the monitor
                // layout's frame writes it.
                on: true
                resting: !appBar.shown
                text: appBar.title
                color: root.surfaceColor
                font.pixelSize: root.sh * 0.05 //24

                TextMetrics {
                    id: titleCell
                    font: titleClip.font
                    text: "M"
                }
            }

            Rectangle {
                visible: appBar.subtitleShown
                color: root.surfaceColor
                anchors.verticalCenter: parent.verticalCenter
                width: root.px
                height: root.sh * 0.05 //24
                antialiasing: false
            }

            Text {
                id: subtitleText
                visible: appBar.subtitleShown
                textFormat: Text.PlainText
                text: appBar.subtitle
                color: root.surfaceColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: root.noteText //16
                // x is this Text's Row position, i.e. everything before it
                // (title, separator, spacings) — cap to the bar's remaining space.
                elide: Text.ElideRight
                width: Math.max(0, Math.min(implicitWidth, content.width - x))
            }
        }
    }
}
