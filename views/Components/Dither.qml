import QtQuick

// The two-colour way to fade something out: every other art pixel of the area
// is covered in the background colour, a checkerboard that reads as a half
// tone on a CRT while the screen keeps to two colours. Lay it over whatever
// would otherwise get a lower opacity.
Canvas {
    id: dither

    property color color: root.surfaceColor
    property int pixel: root.px
    // 1 starts the checkerboard a pixel along: two pieces of one pattern that
    // meet (the arms of a window's shadow) give theirs by where they lie.
    property int phase: 0
    // What it shows isn't the pattern for its size, colour, pixel and phase
    // as they are now: none painted yet, one of them changed since, or a
    // paint asked for while it was hidden.
    property bool stale: true

    antialiasing: false
    smooth: false

    function restyle() {
        stale = true
        requestPaint()
    }

    // A canvas paints whether or not it is shown, and this one is a square
    // per art pixel over a whole list: painted once it is shown, not while a
    // screen that may never show it is made. Shown again with nothing
    // changed (the A–Z list dimmed at every turn to its letters), it keeps
    // what it painted.
    onPaint: {
        if (!visible) {
            stale = true
            return
        }
        var ctx = getContext("2d")
        ctx.reset()
        ctx.fillStyle = dither.color
        var cols = Math.ceil(width / pixel)
        var rows = Math.ceil(height / pixel)
        for (var y = 0; y < rows; ++y)
            for (var x = (y + phase) % 2; x < cols; x += 2)
                ctx.fillRect(x * pixel, y * pixel, pixel, pixel)
        stale = false
    }
    onVisibleChanged: if (visible && stale) requestPaint()
    onWidthChanged: restyle()
    onHeightChanged: restyle()
    onColorChanged: restyle()
    onPixelChanged: restyle()
    onPhaseChanged: restyle()
}
