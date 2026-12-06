import QtQuick
import "ArcadePanelArt.js" as Art

// A two-player arcade cabinet's control panel, with a little of the cabinet
// above and below it, drawn in the theme's two colours: each player's
// ball-top stick and six buttons in two rows of three, and 1P START, COIN
// and 2P START on its front (ArcadePanelArt.js draws it). lit: the inputs
// shown lit, "1" to "6", "coin" and "start" (Arcade Buttons' names), on
// player's side: 2 the right, else the left. Button 7 and 8 aren't on it.
//
// Each of the drawing's cells is cell screen pixels square, so it keeps its
// pixels whole: root.px, a 240-line picture's pixel, by default. A screen
// of fewer lines than that (a 240- or 288-line mode turned on its side,
// whose menus have a band 180 or 216 lines high) still has whole pixels of
// one: there the drawing is bigger against the menus than it was drawn to
// be. The host gives it the room it has (maxWidth, maxHeight), and where
// it doesn't fit there whole it isn't drawn (fits): a drawing squeezed into
// it would lose its pixels, and one cut would lose the cabinet.
Canvas {
    id: panel

    property var lit: []
    property int player: 1
    property int cell: root.px
    property color ink: root.primaryColor
    property real maxWidth: Infinity
    property real maxHeight: Infinity
    readonly property bool fits: Art.width * cell <= maxWidth + 0.01 && Art.height * cell <= maxHeight + 0.01

    width: Art.width * cell
    height: Art.height * cell
    antialiasing: false

    onLitChanged: requestPaint()
    onPlayerChanged: requestPaint()
    onInkChanged: requestPaint()
    onCellChanged: requestPaint()
    // A canvas paints whether or not it is shown: one in a hidden prompt
    // (the capture's, the test's) is drawn once that opens, not at every
    // press meanwhile.
    onVisibleChanged: if (visible) requestPaint()

    // The drawings laid out (Art.draw()), each as its runs of ink, by what
    // it lights and on whose side, the one used last first: the page blinks
    // the line's input, and each of the two pictures it goes between is
    // laid out once (every cell of the cabinet tested against its shapes),
    // not at every blink. A few kept, as the cursor goes from line to line.
    property var drawings: []
    readonly property int keptDrawings: 4
    // The ink a row at a time, each run of it [x, y, length] in cells, one
    // after another in one list.
    function runsOf(lit, player) {
        var side = player === 2 ? 2 : 1
        var key = side + ":" + (lit || []).slice().sort().join(",")
        var kept = drawings.filter(function(d) { return d.key === key })[0]
        if (!kept) {
            var art = Art.draw(lit || [], side)
            var runs = []
            for (var y = 0; y < art.height; y++) {
                var x = 0
                while (x < art.width) {
                    if (art.cells[y * art.width + x] !== 1) {
                        ++x
                        continue
                    }
                    var end = x
                    while (end < art.width && art.cells[y * art.width + end] === 1)
                        ++end
                    runs.push(x, y, end - x)
                    x = end
                }
            }
            kept = { key: key, runs: runs }
        }
        if (drawings[0] !== kept)
            drawings = [kept].concat(drawings.filter(function(d) { return d !== kept })).slice(0, keptDrawings)
        return kept.runs
    }

    // Each run of ink in one rectangle.
    onPaint: {
        if (!visible)
            return
        var ctx = getContext("2d")
        ctx.reset()
        var runs = runsOf(lit, player)
        ctx.fillStyle = panel.ink
        for (var i = 0; i < runs.length; i += 3)
            ctx.fillRect(runs[i] * cell, runs[i + 1] * cell, runs[i + 2] * cell, cell)
    }
}
