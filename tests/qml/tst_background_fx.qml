import QtQuick
import QtTest
import "../../views/Components"
import "../../views/Components/Demo.js" as Demo
import OSDOS.Testing

// What goes on behind the menus (views/Components/BackgroundFx.qml), against
// a stand-in for Main.qml's root: how finely each kind is drawn on a GPU of
// each power, always over its whole area and on the screen's grid; and the
// Demo, its parts one after another by the clock (Demo.js), the next made
// ready before it is due. The software renderer draws no shaders, so what is
// looked at is where each is laid and what it is told.
StandInRoot {
    id: root
    effectsRest: false
    backgroundEffect: ({ shader: "qrc:/none.qsb" })
    backgroundShader: "qrc:/none.qsb"

    BackgroundFx {
        id: fx
        area: Qt.rect(22, 34, 301, 205)
        x: area.x
        y: area.y
        width: area.width
        height: area.height
    }

    // The pictures there are now: what the effect's loaders have made.
    function pictures() {
        var found = []
        for (var i = 0; i < fx.children.length; i++) {
            var item = fx.children[i].item
            if (item && item.origin !== undefined)
                found.push(item)
        }
        return found
    }

    TestCase {
        name: "BackgroundFx"
        when: windowShown

        function init() {
            root.fxTime = 0
            root.effectsRest = false
            root.backgroundShader = "qrc:/none.qsb"
        }

        function test_howFinely_data() {
            return [
                { tag: "pixels, a Pi 4", effect: {}, power: 0, cell: 1 },
                { tag: "pixels, a PC", effect: {}, power: 2, cell: 1 },
                { tag: "smooth, a Pi 4", effect: { smooth: true }, power: 0, cell: 1 },
                { tag: "smooth, a Pi 5", effect: { smooth: true }, power: 1, cell: 1 },
                { tag: "smooth, a PC", effect: { smooth: true }, power: 2, cell: 0.5 },
                { tag: "heavy, a Pi 4", effect: { heavy: true }, power: 0, cell: 2 },
                { tag: "heavy, a Pi 5", effect: { heavy: true }, power: 1, cell: 1 },
                { tag: "heavy, a PC", effect: { heavy: true }, power: 2, cell: 0.5 }
            ]
        }
        function test_howFinely(data) {
            root.fxPower = data.power
            root.backgroundEffect = Object.assign({ shader: "qrc:/none.qsb", look: 1 }, data.effect)
            var now = pictures()
            compare(now.length, 1)
            var picture = now[0]
            compare(picture.cell, data.cell)
            compare(picture.look, 1)
            // One of its pixels, on the screen.
            var pixel = root.px * data.cell
            compare(picture.scale, pixel)
            // On the screen's grid of them, and over all of the area.
            var left = fx.x + picture.x, top = fx.y + picture.y
            compare(left % pixel, 0)
            compare(top % pixel, 0)
            compare(picture.origin.x, left / pixel)
            compare(picture.origin.y, top / pixel)
            verify(picture.x <= 0 && picture.y <= 0)
            verify(picture.x + picture.width * pixel >= fx.width)
            verify(picture.y + picture.height * pixel >= fx.height)
            compare(picture.stage.width * pixel, root.sw)
            compare(picture.stage.height * pixel, root.sh)
        }

        function test_none() {
            root.backgroundEffect = { shader: "qrc:/none.qsb" }
            compare(pictures().length, 1)
            root.effectsRest = true
            compare(pictures().length, 0)
            root.effectsRest = false
            root.backgroundShader = ""
            compare(pictures().length, 0)
        }

        readonly property var parts: [{ shader: "qrc:/a.qsb", span: 10 }, { shader: "qrc:/b.qsb", span: 20, heavy: true },
                                      { shader: "qrc:/c.qsb", span: 6 }]

        function test_demoClock() {
            var at = function(time) { var now = Demo.at(parts, time); return [now.index, now.clock] }
            compare(at(0), [0, 0])
            compare(at(9.5), [0, 9.5])
            compare(at(10), [1, 0])
            compare(at(29), [1, 19])
            compare(at(30), [2, 0])
            compare(at(36), [0, 0])
            compare(at(36 * 7 + 31), [2, 1])
            compare(Demo.at([], 5).index, -1)
        }

        function test_demoParts() {
            root.fxPower = 0
            root.backgroundEffect = { shader: "qrc:/a.qsb", parts: parts }
            root.fxTime = 3
            var now = pictures()
            compare(now.length, 1)
            compare([String(now[0].fragmentShader), now[0].clock, now[0].span, now[0].cell], ["qrc:/a.qsb", 3, 10, 1])
            verify(now[0].width >= fx.width / root.px)
            // The next one ready, out of sight, before it is due.
            root.fxTime = 7
            now = pictures()
            compare(now.length, 2)
            compare(String(now[1].fragmentShader), "qrc:/b.qsb")
            compare([now[1].width, now[1].height, now[1].clock], [1, 1, 0])
            verify(now[1].mapToItem(fx, 0, 0).x + 2 * root.px < 0)
            var made = now[1]
            // Its turn: the one that was made, over the whole area.
            root.fxTime = 12
            now = pictures()
            compare(now.length, 1)
            verify(now[0] === made)
            compare([now[0].clock, now[0].span, now[0].cell], [2, 20, 2])
            verify(now[0].width * 2 * root.px >= fx.width)
            compare(now[0].mapToItem(fx, 0, 0).x, now[0].x)
            // The last, and round to the first.
            root.fxTime = 33
            compare(pictures().map(function(p) { return String(p.fragmentShader) }), ["qrc:/a.qsb", "qrc:/c.qsb"])
            root.fxTime = 36.5
            now = pictures()
            compare(now.length, 1)
            compare([String(now[0].fragmentShader), now[0].clock], ["qrc:/a.qsb", 0.5])
            root.backgroundEffect = {}
        }
    }
}
