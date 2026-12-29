import QtQuick

// The ground the OSD is drawn on, as Settings' OSD BACKGROUND has it
// (root.osdBackground):
//   FULL    the colour scheme's background all over (the default);
//   WINDOW  a window of it behind what a view shows (root.osdWindow), black
//           around it, framed as Settings' WINDOW FRAME has it
//           (root.osdFrame): ON a line in the scheme's colour, or the skin's
//           frame (Settings → Look → Skin, root.skin.window); OFF none; SHADOW the
//           frame and a shadow below and to the right, like a DOS window's;
//   OFF     none: black, the menus in the scheme's lighter colour on it, as a
//           deck's OSD with nothing playing (root.surfaceColor is then black).
//
// Main.qml lays one under every view. A full-screen layer that hides the view
// under it (PromptScreen, the on-screen keyboard, an info screen) lays its own,
// so the window goes on under it just as it was. It is laid out in screen
// coordinates, in a layer that fills the screen: anchors.fill its area, or a
// strip of it (the keyboard's, below the title bar), and the window shows
// through that strip as it lies on the screen.
//
// Over the window's ground goes the background effect (Settings → Look → Effects → Background
// Effect, or the theme's: BackgroundFx), the same picture under every ground.
// One laid over a view `cover`s it: the selector effect plays round a selected
// line in front of it only (Main.qml's root.selector).
//
// A monitor layout's frame (Settings → Look → Menu Layout, Main.qml's
// root.chrome) has its own ground, over this one, with the background
// effect on it in the layout's colours, and this one stays in the colour
// scheme's two colours under it. A layer that takes the whole screen
// over a view in that frame takes it out of the frame while it is up (the
// on-screen keyboard, an info screen): the frame's colours rest, and this is
// its ground as in every layout. One laid `inLayout` is asked in the frame
// instead (PromptScreen): it covers what the view shows, in the layout's
// ground colour with the frame's effect going on over it, and leaves the
// frame round it.
//
//     OsdGround { anchors.fill: parent }
Item {
    id: ground

    // Laid over a view, hiding it (true but for Main.qml's, under them all).
    property bool cover: true
    readonly property bool covering: cover && visible
    // Laid over a view to ask in the layout's frame, where one is up.
    property bool inLayout: false
    readonly property bool paned: inLayout && root.monitorInk === true
    readonly property string frameRole: "layer"
    function tellFrame() {
        if (root.chrome)
            root.chrome.shown(ground, covering && inLayout)
    }
    onCoveringChanged: {
        root.coverShown(ground, covering)
        tellFrame()
    }
    Component.onCompleted: {
        if (covering)
            root.coverShown(ground, true)
        tellFrame()
    }
    Component.onDestruction: {
        root.coverShown(ground, false)
        if (root.chrome)
            root.chrome.shown(ground, false)
    }
    // Whether it hides an item laid under it (Main.qml's underCover()): one
    // outside its layer, wholly inside what it covers on the screen (in a
    // monitor layout's frame, the frame's inside alone; a keyboard's, all
    // below the title bar).
    function hides(item) {
        if (!covering || !item)
            return false
        for (var p = item; p; p = p.parent) {
            if (p === ground.parent)
                return false
        }
        var over = paned ? pane : ground
        var area = over.mapToItem(null, 0, 0, over.width, over.height)
        var box = item.mapToItem(null, 0, 0, item.width, item.height)
        // A pixel either way for a place worked out in fractions.
        return box.x >= area.x - 1 && box.y >= area.y - 1
               && box.x + box.width <= area.x + area.width + 1
               && box.y + box.height <= area.y + area.height + 1
    }
    // The scheme's two colours, whatever a monitor layout's frame draws in.
    readonly property color ink: root.monitorInk === true ? root.schemeInk : root.primaryColor
    readonly property color paper: root.monitorInk === true ? root.schemePaper : root.surfaceColor

    // Black around the window. Main.qml turns it off over a video playing
    // behind the menus, which then shows there whole.
    property bool surround: true

    // Where the stage's top lies in this ground's parent, and the whole of
    // the screen in the stage's coordinates: the stage itself for a layer on
    // it; Main.qml's, under the views, is the screen's on a screen taller
    // than wide, the stage a band across its middle (root.stageY down).
    property real bandY: 0
    property rect wholeArea: Qt.rect(0, 0, root.sw, root.sh)

    readonly property bool windowed: root.osdBackground === "Window"
    readonly property bool framed: root.osdFrame !== "Off"
    // A DOS window's shadow, a few art pixels deep both ways, dithered: it
    // darkens the video it falls on, every other art pixel black; on the black
    // around the window, where there is nothing to darken, it is a half tone
    // of the window's colour instead.
    readonly property bool shadowed: windowed && root.osdFrame === "Shadow"
    readonly property real shadowDepth: 6 * root.px

    clip: windowed && !paned

    // In a monitor layout's frame: what the view shows covered, the frame
    // left round it.
    Rectangle {
        id: pane
        visible: ground.paned
        x: ground.paned ? root.chrome.cover.x - ground.x : 0
        y: ground.paned ? root.chrome.cover.y - ground.y : 0
        width: ground.paned ? root.chrome.cover.width : 0
        height: ground.paned ? root.chrome.cover.height : 0
        color: ground.paned && root.menuPalette ? root.menuPalette.ground : "transparent"
        // Studio Monitor's inside has round corners: the frame shows in them.
        radius: ground.paned ? root.chrome.coverCorner : 0
        antialiasing: radius > 0
    }

    Rectangle {
        anchors.fill: parent
        visible: !ground.paned && (!ground.windowed || ground.surround)
        color: ground.windowed ? "#000000" : ground.paper
    }

    // The shadow's two arms, down the window's right side and along its foot
    // (only those: over a video the window lets the picture through), one
    // checkerboard across both.
    Repeater {
        model: ground.shadowed && !ground.paned ? [
            Qt.rect(root.osdWindow.x + root.osdWindow.width, root.osdWindow.y + ground.shadowDepth,
                    ground.shadowDepth, root.osdWindow.height),
            Qt.rect(root.osdWindow.x + ground.shadowDepth, root.osdWindow.y + root.osdWindow.height,
                    root.osdWindow.width - ground.shadowDepth, ground.shadowDepth)
        ] : []
        Dither {
            required property rect modelData
            x: modelData.x - ground.x
            y: modelData.y + ground.bandY - ground.y
            width: modelData.width
            height: modelData.height
            color: ground.surround ? ground.paper : "#000000"
            phase: Math.round(modelData.x / root.px + modelData.y / root.px) % 2
        }
    }

    // The window, framed: placed where it lies on the screen, whatever part of
    // the screen this ground covers.
    Rectangle {
        visible: ground.windowed && !ground.paned
        x: root.osdWindow.x - ground.x
        y: root.osdWindow.y + ground.bandY - ground.y
        width: root.osdWindow.width
        height: root.osdWindow.height
        // The skin's frame draws the window whole, its middle too: what the
        // picture leaves clear (a rounded corner) shows what is around it.
        color: ground.framed && skinnedFrame.shown ? "transparent" : ground.paper
        border.color: ground.ink
        border.width: ground.framed && !skinnedFrame.shown ? root.px : 0
        antialiasing: false

        SkinImage {
            id: skinnedFrame
            anchors.fill: parent
            visible: ground.framed
            part: root.skin.window
            ink: ground.ink
            paper: ground.paper
        }
    }

    // The background effect: in the window, inside its frame (the skin's
    // border, or the line's art pixel), or over the whole screen without
    // one; or, for a theme's along the foot ("area": "foot"), from the
    // screen's foot up through the window. In a monitor layout's frame, the
    // frame's over what is covered, in the layout's colours.
    BackgroundFx {
        id: groundFx
        readonly property bool paned: ground.paned && root.menuPalette !== null
        ink: paned ? root.menuPalette.ink : ground.ink
        paper: paned ? root.menuPalette.ground : ground.paper
        readonly property rect win: ground.windowed ? root.osdWindow : ground.wholeArea
        readonly property var border: ground.windowed && ground.framed
                                      ? (skinnedFrame.shown ? root.skin.window.border : [1, 1, 1, 1]) : [0, 0, 0, 0]
        area: paned ? root.chrome.cover
              : root.backgroundEffect.area === "foot"
              ? Qt.rect(win.x, win.y, win.width, ground.wholeArea.y + ground.wholeArea.height - win.y)
              : Qt.rect(win.x + border[0] * root.px, win.y + border[1] * root.px,
                        win.width - (border[0] + border[2]) * root.px,
                        win.height - (border[1] + border[3]) * root.px)
        x: area.x - ground.x
        y: area.y + ground.bandY - ground.y
        width: area.width
        height: area.height
    }
    // The frame's colour over it again in the corners of what is covered.
    FrameCorners {
        objectName: "groundCorners"
        anchors.fill: pane
        visible: groundFx.paned && groundFx.visible && pane.radius > 0
        corner: pane.radius
        color: groundFx.paned ? root.menuPalette.accent : "transparent"
    }
}
