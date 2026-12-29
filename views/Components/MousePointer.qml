import QtQuick

// The mouse's pointer, drawn the way the OSD draws everything: in the
// picture's own pixels (root.px each), the theme's two colours, an arrow with
// its outline. Its top-left pixel is the point it points at, so the host sets
// x and y to the mouse's position (moveTo()). Main.qml shows and hides it.
Item {
    id: pointer

    // Whether the selection follows it. Not from an arrow pressed until it is
    // moved on purpose, a good way from where it was then: an air mouse's
    // pointer moves with the hand that presses the remote's arrows, and took
    // the selection back, so that OK chose what lay under it.
    property bool leads: true
    readonly property real stray: 0.15      // of the screen's width or height
    property real restX: 0
    property real restY: 0
    property bool placed: false             // the mouse has been moved at all

    function arrowPressed() {
        leads = false
        restX = x
        restY = y
    }
    function moveTo(toX, toY) {
        x = toX
        y = toY
        if (!placed) {
            placed = true
            restX = x
            restY = y
        }
        if (Math.abs(x - restX) > root.sw * stray || Math.abs(y - restY) > root.sh * stray)
            leads = true
    }

    // X outline, # fill.
    readonly property var art: [
        "X..........",
        "XX.........",
        "X#X........",
        "X##X.......",
        "X###X......",
        "X####X.....",
        "X#####X....",
        "X######X...",
        "X#######X..",
        "X########X.",
        "X#####XXXXX",
        "X##X##X....",
        "X#X.X##X...",
        "XX..X##X...",
        "X....X##X..",
        ".....X##X..",
        "......XX..."
    ]
    // The drawn pixels: { x, y, fill }.
    readonly property var cells: {
        var out = []
        for (var y = 0; y < art.length; y++)
            for (var x = 0; x < art[y].length; x++)
                if (art[y][x] !== ".")
                    out.push({ x: x, y: y, fill: art[y][x] === "#" })
        return out
    }

    width: art[0].length * root.px
    height: art.length * root.px

    Repeater {
        model: pointer.cells
        Rectangle {
            x: modelData.x * root.px
            y: modelData.y * root.px
            width: root.px
            height: root.px
            color: modelData.fill ? root.primaryColor : root.surfaceColor
            antialiasing: false
        }
    }
}
