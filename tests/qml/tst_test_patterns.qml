import QtQuick
import QtTest
import OSDOS.Testing

// Settings → Screen → Test Patterns, views/TestPatterns.qml: the 240p Test Suite's
// pictures, every one of them there and loading; ◄ ► through the patterns
// and round, ▲ ▼ through a pattern's kinds; the name and keys over it as it
// opens and changes, gone after a few seconds or with select; the effects
// resting and the screen saver waiting while it is up; back leaving.
StandInRoot {
    id: root
    // The app's own font, for what is measured in it (a pattern's help).
    FontLoader {
        id: vcrFont
        source: "../../assets/fonts/VCR_OSD_MONO_1.001.ttf"
    }
    property int backs: 0

    QtObject {
        id: idleTracker
        property bool viewActive: false
        property int resets: 0
        function resetActivity() { resets++ }
    }

    Loader {
        id: loader
        width: root.sw
        height: root.sh
        focus: true
    }
    Connections {
        target: loader.item
        ignoreUnknownSignals: true
        function onGoBack() { root.backs++ }
    }

    TestCase {
        name: "TestPatterns"
        when: windowShown

        function init() {
            root.backs = 0
            root.sh = Qt.binding(function() { return root.height })
            root.sw = Qt.binding(function() { return root.width })
            idleTracker.viewActive = false
            idleTracker.resets = 0
        }
        function cleanup() {
            loader.source = ""
        }
        function open() {
            loader.source = Qt.resolvedUrl("../../views/TestPatterns.qml")
            verify(loader.item !== null, "loaded TestPatterns.qml")
            loader.item.forceActiveFocus()
            return loader.item
        }
        function child(item, name) {
            if (item.objectName === name)
                return item
            for (var i = 0; i < item.children.length; i++) {
                var found = child(item.children[i], name)
                if (found)
                    return found
            }
            return null
        }
        function findText(item, text) {
            if (item.text !== undefined && String(item.text).indexOf(text) >= 0 && item.visible)
                return item
            for (var i = 0; i < item.children.length; i++) {
                var found = findText(item.children[i], text)
                if (found)
                    return found
            }
            return null
        }

        // Up, the effects rest and the screen saver waits; gone, both are
        // as they were.
        function test_restsWhileUp() {
            var page = open()
            compare(root.restLayers.length, 1)
            verify(idleTracker.viewActive)
            loader.source = ""
            compare(root.restLayers.length, 0)
            verify(!idleTracker.viewActive)
            compare(idleTracker.resets, 1)
        }

        // The Grid first, the suite's 640 × 480 one on a screen of 480 lines,
        // its 320 × 240 one on 240, scaled whole to the screen's height in
        // the middle.
        function test_gridBySize() {
            var page = open()
            compare(page.pattern.name, "Grid")
            compare(page.kind.image, "grid-480.png")
            var art = child(page, "patternArt")
            compare(art.height * art.scale, root.sh)
            compare(art.width * art.scale, root.sh * 4 / 3)
            loader.source = ""
            root.sh = 240
            page = open()
            compare(page.kind.image, "grid-240.png")
            art = child(page, "patternArt")
            compare(art.height * art.scale, 240)
        }

        // On a screen of 288 or 576 lines (or any other a whole number of the
        // Grid's 16-line squares, but 240 and 480), the Grid is drawn on them
        // one for one, as the suite draws it: squares of 16 with a border a
        // line wide and a 2 × 2 dot, red round the edge, white inside, over
        // the screen's height and 4:3 across. Elsewhere, the suite's picture.
        function test_drawnGrid() {
            var sizes = [[288, 24, 18], [576, 48, 36]]
            for (var i = 0; i < sizes.length; i++) {
                loader.source = ""
                root.sh = sizes[i][0]
                var page = open()
                compare(page.kind.draw, "grid")
                compare(page.kind.w, sizes[i][1] * 16)
                compare(page.kind.h, sizes[i][2] * 16)
                var art = child(page, "patternArt")
                compare(art.scale, 1)
                var canvas = child(page, "patternDrawn")
                verify(canvas.visible)
                verify(!child(page, "patternImage").visible)
                // The canvas's own pixels, as drawn: the corner square red,
                // its dot red; the next square white, its middle black and
                // its dot white; the edge's last square red at the foot.
                var w = sizes[i][1] * 16, h = sizes[i][2] * 16
                tryVerify(function() { return canvas.available }, 3000)
                var ctx = canvas.getContext("2d")
                function at(x, y) {
                    var d = ctx.getImageData(x, y, 1, 1).data
                    return [d[0], d[1], d[2]]
                }
                var red = [255, 0, 0], white = [255, 255, 255], black = [0, 0, 0]
                tryVerify(function() { return at(0, 0)[0] === 255 }, 3000, "the grid is drawn")
                compare(at(0, 0), red)
                compare(at(7, 7), red)
                compare(at(16, 16), white)
                compare(at(19, 19), black)
                compare(at(23, 24), white)
                compare(at(31, 20), white)
                compare(at(w - 1, h - 1), red)
                compare(at(w - 9, h - 9), red)
            }
            // A screen of 1080 lines isn't a whole number of squares: the
            // suite's 640 × 480 picture, scaled.
            loader.source = ""
            root.sh = 1080
            page = open()
            compare(page.kind.image, "grid-480.png")
            verify(!child(page, "patternDrawn").visible)
        }

        // What the patterns say is spelt as their names are (COLOR BARS,
        // GRAY RAMP): American, one spelling.
        function test_oneSpelling() {
            var page = open()
            for (var p = 0; p < page.patterns.length; p++) {
                var said = [page.patterns[p].name, page.patterns[p].help]
                    .concat(page.patterns[p].kinds.map(function(k) { return k.name || "" })).join(" ")
                verify(!/colour|centre|grey/i.test(said), page.patterns[p].name + ": " + said)
            }
        }

        // Every pattern's help, in the app's font on 480 and on 240 lines, in
        // Standard and in Camcorder: four lines at most, and the name, the
        // help and the keys all inside the box, the box on the screen. On
        // whole pixels, and in letters that can be read: on 240 lines one
        // between two lines, or of seven pixels, loses its thin strokes.
        function test_helpFitsItsBox_data() {
            return [{ tag: "Standard", layout: "Standard", lines: 480 }, { tag: "Camcorder", layout: "Camcorder", lines: 480 },
                    { tag: "Standard, 240 lines", layout: "Standard", lines: 240 },
                    { tag: "Camcorder, 240 lines", layout: "Camcorder", lines: 240 },
                    { tag: "Standard, 288 lines", layout: "Standard", lines: 288 }]
        }
        function test_helpFitsItsBox(data) {
            tryVerify(function() { return vcrFont.status === FontLoader.Ready })
            root.globalFont = vcrFont.name
            root.menuLayout = data.layout
            root.sh = data.lines
            root.sw = data.lines * 4 / 3
            var page = open()
            var box = child(page, "patternInfo")
            var help = child(page, "patternHelp")
            verify(box !== null && help !== null)
            var column = help.parent
            var tooLong = [], between = []
            compare(help.font.pixelSize, Math.round(root.helpText))
            verify(help.font.pixelSize >= 11, help.font.pixelSize)
            for (var p = 0; p < page.patterns.length; p++) {
                page.patternIndex = p
                page.infoShown = true
                var top = column.mapToItem(box, 0, 0).y
                var inside = top >= box.border.width && top + column.height <= box.height - box.border.width
                var onScreen = box.mapToItem(page, 0, box.height).y <= page.height
                if (help.lineCount > 4 || !inside || !onScreen)
                    tooLong.push(page.patterns[p].name + ": " + help.lineCount + " lines")
                for (var t = 0; t < column.children.length; t++) {
                    var at = column.children[t].mapToItem(page, 0, 0)
                    if (at.x !== Math.round(at.x) || at.y !== Math.round(at.y))
                        between.push(page.patterns[p].name + ": " + at.x + ", " + at.y)
                }
            }
            root.globalFont = "monospace"
            root.menuLayout = "Standard"
            compare(tooLong, [])
            compare(between, [])
        }

        // What the patterns say reads plainly: an apostrophe only inside a
        // word ("A tube's"), never one left over after a word ("the edges',").
        function test_noStrayApostrophe() {
            var page = open()
            for (var p = 0; p < page.patterns.length; p++)
                verify(!/'(?![a-z])/i.test(page.patterns[p].help), page.patterns[p].name + ": " + page.patterns[p].help)
        }

        // Every pattern's every kind is there and loads: a picture, a tile,
        // or a colour over the whole screen.
        function test_everyPatternLoads() {
            var page = open()
            for (var p = 0; p < page.patterns.length; p++) {
                for (var k = 0; k < page.patterns[p].kinds.length; k++) {
                    var kind = page.kind
                    if (kind.color !== undefined) {
                        verify(!child(page, "patternArt").visible)
                    } else {
                        var image = child(page, kind.image !== undefined ? "patternImage" : "patternTile")
                        verify(image.visible)
                        tryCompare(image, "status", Image.Ready, 2000,
                                   page.pattern.name + " " + (kind.image || kind.tile) + " loads")
                    }
                    keyClick(Qt.Key_Down)
                }
                keyClick(Qt.Key_Right)
            }
            compare(page.pattern.name, "Grid")
        }

        // ◄ ► through the patterns and round; ▲ ▼ through a pattern's
        // kinds and round, from its first on each pattern; nothing on a
        // pattern of one kind.
        function test_keys() {
            var page = open()
            keyClick(Qt.Key_Left)
            compare(page.pattern.name, "Solid Color")
            compare(page.kind.name, "White")
            keyClick(Qt.Key_Up)
            compare(page.kind.name, "Blue")
            keyClick(Qt.Key_Right)
            compare(page.pattern.name, "Grid")
            keyClick(Qt.Key_Down)
            compare(page.kindIndex, 0)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Right)
            compare(page.pattern.name, "Convergence")
            keyClick(Qt.Key_Down)
            compare(page.title, "Convergence: Crosses (2/5)")
            verify(findText(page, "Convergence: Crosses (2/5)") !== null)
            keyClick(Qt.Key_Escape)
            compare(root.backs, 1)
        }

        // The name, what it is for and the keys over the pattern as it
        // opens, gone after a few seconds; back with a change or select,
        // and select hides them again.
        function test_info() {
            var page = open()
            var info = child(page, "patternInfo")
            verify(info.visible)
            verify(findText(page, "[◄►]:PATTERN [ENTER]:HIDE [ESC]:BACK") !== null)
            verify(findText(page, "red squares just show") !== null)
            // As long as a help not read yet takes to read, and a few seconds
            // for another kind of a pattern.
            var timer = page.infoTime
            verify(timer > 7000 && timer < 12000, timer)
            page.msPerLetter = 0
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Return)
            compare(page.infoTime, 4000)
            tryCompare(info, "visible", false, 6000)
            page.msPerLetter = 60
            keyClick(Qt.Key_Right)
            verify(info.visible)
            keyClick(Qt.Key_Return)
            verify(!info.visible)
            keyClick(Qt.Key_Return)
            verify(info.visible)
            keyClick(Qt.Key_Right)
            verify(findText(page, "[◄►]:PATTERN [▲▼]:KIND [ENTER]:HIDE [ESC]:BACK") !== null)
            verify(page.infoTime > 7000, page.infoTime)
            keyClick(Qt.Key_Down)
            verify(info.visible)
            compare(page.infoTime, 4000)
        }
    }
}
